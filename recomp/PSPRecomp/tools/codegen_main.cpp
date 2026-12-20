#include "psprecomp/common.hpp"
#include "psprecomp/decoder.hpp"
#include "psprecomp/codegen_policy.hpp"
#include "psprecomp/elf32.hpp"
#include "psprecomp/program_analysis.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <charconv>
#include <filesystem>
#include <cmath>
#include <limits>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <iterator>
#include <map>
#include <regex>
#include <string_view>
#include <set>
#include <sstream>
#include <vector>

// P3P3DS: cleared by --no-transfer-records (see main).
bool g_record_transfers = true;
std::vector<std::uint32_t> g_extra_entries;
// Experimental S1 register lowering, disabled for traced or diagnostic code.
bool g_local_integer_leaves = false;
// P3P3DS: --block-trace (diagnostic builds only): every generated block stores
// its guest address in psp_host_block for the New 3DS sampler.
bool g_block_trace = false;

namespace {
struct Function {
    std::string name;
    std::uint32_t address{};
    std::uint32_t size{};
    bool is_cfg{false};
};

std::uint32_t parse_hex(std::string text) {
    if (text.starts_with("0x") || text.starts_with("0X")) text.erase(0, 2);
    std::uint32_t value{};
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    if (result.ec != std::errc{}) throw psprecomp::Error("Invalid hex value: " + text);
    return value;
}

std::vector<Function> load_functions(const std::filesystem::path &path) {
    std::ifstream in(path);
    if (!in) throw psprecomp::Error("Cannot open function CSV: " + path.string());
    std::vector<Function> out;
    std::string line;
    std::size_t line_number = 0;
    while (std::getline(in, line)) {
        ++line_number;
        if (line.empty() || line[0] == '#' || line.starts_with("name,")) continue;
        std::stringstream stream(line);
        std::string name, address, size_str;
        if (!std::getline(stream, name, ',') || !std::getline(stream, address, ',') || !std::getline(stream, size_str)) {
            throw psprecomp::Error("Invalid function CSV line " + std::to_string(line_number));
        }
        while (!size_str.empty() && std::isspace(static_cast<unsigned char>(size_str.front()))) size_str.erase(0, 1);
        while (!size_str.empty() && std::isspace(static_cast<unsigned char>(size_str.back()))) size_str.pop_back();

        bool is_cfg = (size_str == "auto" || size_str == "cfg" || size_str == "AUTO" || size_str == "CFG" || size_str == "0" || size_str == "0x0" || size_str == "0x00000000");
        std::uint32_t size_val = 0;
        if (!is_cfg) {
            size_val = parse_hex(size_str);
            if (size_val == 0) is_cfg = true;
        }
        out.push_back({name, parse_hex(address), size_val, is_cfg});
    }
    return out;
}

std::string safe_name(const std::string &name, std::uint32_t address) {
    std::string out;
    for (char c : name) out += (std::isalnum(static_cast<unsigned char>(c)) || c == '_') ? c : '_';
    if (out.empty() || std::isdigit(static_cast<unsigned char>(out.front()))) {
        out = "fn_" + psprecomp::hex32(address).substr(2) + "_" + out;
    }
    return out;
}

std::string cpp_escape(const std::string &text) {
    std::string out;
    for (char c : text) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else out += c;
    }
    return out;
}

std::string reg(std::uint32_t index) {
    // Allegrex/MIPS $zero is immutable. Emitting a literal lets the host
    // compiler fold branches/arithmetic instead of materializing a load from
    // AllegrexContext for every source-register use of r0.
    if (index == 0u) return "0u";
    return "ctx.gpr[" + std::to_string(index) + "]";
}

// P3P3DS: --native-leaves <file>: strict leaf functions whose generated body
// calls a hand-written native implementation instead of the translation. One
// per line: address size fnv1a32 function header ('#' comments). The hash of
// the (patched) code words must match, else generation fails.
struct NativeLeaf { std::uint32_t size{}, hash{}; std::string function, header; };
std::map<std::uint32_t, NativeLeaf> g_native_leaves;

// Optional block accelerators execute before the existing translation. Check
// both the loop and its helper before installing any shortcut.
struct NativeBlock {
    NativeLeaf loop;
    std::uint32_t helper{}, helper_size{}, helper_hash{};
};
std::map<std::uint32_t, NativeBlock> g_native_blocks;

std::map<std::uint32_t, std::uint32_t> g_stack_ranges;

void load_native_leaves(const std::filesystem::path &path) {
    std::ifstream in(path);
    if (!in) throw psprecomp::Error("Cannot open native leaf list " + path.string());
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream fields(line);
        std::string address, size, hash;
        NativeLeaf leaf;
        if (!(fields >> address) || address[0] == '#') continue;
        if (address == "stack-range") {
            std::uint32_t begin, end;
            if (!(fields >> std::setbase(0) >> begin >> end) || begin >= end || (begin | end) % 4)
                throw psprecomp::Error("Bad stack range: " + line);
            g_stack_ranges[begin] = end;
            continue;
        }
        if (address == "block") {
            NativeBlock block;
            std::uint32_t pc;
            if (!(fields >> std::setbase(0) >> pc >> block.loop.size >> block.loop.hash
                         >> block.loop.function >> block.loop.header >> block.helper
                         >> block.helper_size >> block.helper_hash))
                throw psprecomp::Error("Bad native block line: " + line);
            g_native_blocks[pc] = block;
            continue;
        }
        if (!(fields >> size >> hash >> leaf.function >> leaf.header)) throw psprecomp::Error("Bad native leaf line: " + line);
        leaf.size = static_cast<std::uint32_t>(std::stoul(size, nullptr, 0));
        leaf.hash = static_cast<std::uint32_t>(std::stoul(hash, nullptr, 0));
        g_native_leaves[static_cast<std::uint32_t>(std::stoul(address, nullptr, 0))] = leaf;
    }
}

// History of the retired lower_constant_gpr_writes pass:
// P3P3DS: build the result in a separate buffer. The original in-place
// text.replace() was O(n^2) and did not finish for whole-.text units.
//
// P3P3DS: choose the destination while the decoded register is still known.
// Both forms close with ")" after the expression. A write to $zero must
// still evaluate its operand (including guest memory reads and faults).
enum class GprMode { Checked, Direct, Local };

std::string local_gpr(std::uint32_t index) {
    return index ? "g" + std::to_string(index) : "0u";
}

std::string gpr_write(std::uint32_t index, GprMode mode) {
    if (mode == GprMode::Checked || index >= 32u)
        return "ctx.set_gpr(" + std::to_string(index) + ", ";
    return index == 0u ? "(void)(" : (mode == GprMode::Local ? local_gpr(index) : reg(index)) + " = (";
}

std::string emit_regular(const psprecomp::DecodedInstruction &d, std::uint32_t pc, GprMode mode = GprMode::Direct) {
    const auto reg = mode == GprMode::Local ? local_gpr : ::reg;
    const auto imm = static_cast<std::int32_t>(d.immediate);
    const auto uimm = static_cast<std::uint16_t>(d.immediate);
    std::ostringstream out;
    // P3P3DS: exact fault/store PC in diagnostic mode; no instruction events.
    using K = psprecomp::OpcodeKind;
    if (d.kind==K::Sw || d.kind==K::Swl || d.kind==K::Swr || d.kind==K::Sh || d.kind==K::Sb ||
        d.kind==K::Swc1 || d.kind==K::Svs || d.kind==K::Svq || d.kind==K::Lw || d.kind==K::Lh ||
        d.kind==K::Lhu || d.kind==K::Lb || d.kind==K::Lbu || d.kind==K::Lwl || d.kind==K::Lwr ||
        d.kind==K::Lwc1 || d.kind==K::Lvs || d.kind==K::Lvq)
        out << "    if (rt.frontier_diagnostics) rt.diagnostic_pc = " << psprecomp::hex32(pc) << "u;\n";
    switch (d.kind) {
    case psprecomp::OpcodeKind::Nop: out << "    // nop\n"; break;
    case psprecomp::OpcodeKind::Sync:
    case psprecomp::OpcodeKind::Cache:
        out << psprecomp::codegen::memory_ordering_statement(d.kind);
        break;
    case psprecomp::OpcodeKind::Addiu: out << "    " << gpr_write(d.rt, mode) << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "));\n"; break;
    case psprecomp::OpcodeKind::Slti: out << "    " << gpr_write(d.rt, mode) << "static_cast<std::int32_t>(" << reg(d.rs) << ") < " << imm << " ? 1u : 0u);\n"; break;
    case psprecomp::OpcodeKind::Sltiu: out << "    " << gpr_write(d.rt, mode) << reg(d.rs) << " < static_cast<std::uint32_t>(" << imm << ") ? 1u : 0u);\n"; break;
    case psprecomp::OpcodeKind::Andi: out << "    " << gpr_write(d.rt, mode) << reg(d.rs) << " & " << uimm << "u);\n"; break;
    case psprecomp::OpcodeKind::Ori: out << "    " << gpr_write(d.rt, mode) << reg(d.rs) << " | " << uimm << "u);\n"; break;
    case psprecomp::OpcodeKind::Xori: out << "    " << gpr_write(d.rt, mode) << reg(d.rs) << " ^ " << uimm << "u);\n"; break;
    case psprecomp::OpcodeKind::Lui: out << "    " << gpr_write(d.rt, mode) << uimm << "u << 16u);\n"; break;
    case psprecomp::OpcodeKind::Add:
        out << "    { const bool signed_ok = ctx.execute_signed_add(" << d.rd << "u, " << d.rs << "u, " << d.rt
            << "u);\n"
            << "      if (!signed_ok) { rt.arithmetic_overflow(" << psprecomp::hex32(pc) << "u, "
            << psprecomp::hex32(d.word) << "u); return; } }\n";
        break;
    case psprecomp::OpcodeKind::Addu: out << "    " << gpr_write(d.rd, mode) << reg(d.rs) << " + " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Sub:
        out << "    { const bool signed_ok = ctx.execute_signed_sub(" << d.rd << "u, " << d.rs << "u, " << d.rt
            << "u);\n"
            << "      if (!signed_ok) { rt.arithmetic_overflow(" << psprecomp::hex32(pc) << "u, "
            << psprecomp::hex32(d.word) << "u); return; } }\n";
        break;
    case psprecomp::OpcodeKind::Subu: out << "    " << gpr_write(d.rd, mode) << reg(d.rs) << " - " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::And: out << "    " << gpr_write(d.rd, mode) << reg(d.rs) << " & " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Or: out << "    " << gpr_write(d.rd, mode) << reg(d.rs) << " | " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Xor: out << "    " << gpr_write(d.rd, mode) << reg(d.rs) << " ^ " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Nor: out << "    " << gpr_write(d.rd, mode) << "~(" << reg(d.rs) << " | " << reg(d.rt) << "));\n"; break;
    case psprecomp::OpcodeKind::Slt: out << "    " << gpr_write(d.rd, mode) << "static_cast<std::int32_t>(" << reg(d.rs) << ") < static_cast<std::int32_t>(" << reg(d.rt) << ") ? 1u : 0u);\n"; break;
    case psprecomp::OpcodeKind::Sltu: out << "    " << gpr_write(d.rd, mode) << reg(d.rs) << " < " << reg(d.rt) << " ? 1u : 0u);\n"; break;
    case psprecomp::OpcodeKind::Max: out << "    " << gpr_write(d.rd, mode) << "static_cast<std::int32_t>(" << reg(d.rs) << ") > static_cast<std::int32_t>(" << reg(d.rt) << ") ? " << reg(d.rs) << " : " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Min: out << "    " << gpr_write(d.rd, mode) << "static_cast<std::int32_t>(" << reg(d.rs) << ") < static_cast<std::int32_t>(" << reg(d.rt) << ") ? " << reg(d.rs) << " : " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Movz:
        out << "    if (" << reg(d.rt) << " == 0u) " << gpr_write(d.rd, mode) << reg(d.rs) << ");\n";
        break;
    case psprecomp::OpcodeKind::Movn:
        out << "    if (" << reg(d.rt) << " != 0u) " << gpr_write(d.rd, mode) << reg(d.rs) << ");\n";
        break;
    case psprecomp::OpcodeKind::Sll: out << "    " << gpr_write(d.rd, mode) << reg(d.rt) << " << " << d.sa << "u);\n"; break;
    case psprecomp::OpcodeKind::Srl: out << "    " << gpr_write(d.rd, mode) << reg(d.rt) << " >> " << d.sa << "u);\n"; break;
    case psprecomp::OpcodeKind::Sra: out << "    " << gpr_write(d.rd, mode) << "static_cast<std::uint32_t>(static_cast<std::int32_t>(" << reg(d.rt) << ") >> " << d.sa << "u));\n"; break;
    case psprecomp::OpcodeKind::Rotr: out << "    " << gpr_write(d.rd, mode) << "std::rotr(" << reg(d.rt) << ", " << d.sa << "));\n"; break;
    case psprecomp::OpcodeKind::Sllv: out << "    " << gpr_write(d.rd, mode) << reg(d.rt) << " << (" << reg(d.rs) << " & 31u));\n"; break;
    case psprecomp::OpcodeKind::Srlv: out << "    " << gpr_write(d.rd, mode) << reg(d.rt) << " >> (" << reg(d.rs) << " & 31u));\n"; break;
    case psprecomp::OpcodeKind::Srav: out << "    " << gpr_write(d.rd, mode) << "static_cast<std::uint32_t>(static_cast<std::int32_t>(" << reg(d.rt) << ") >> (" << reg(d.rs) << " & 31u)));\n"; break;
    case psprecomp::OpcodeKind::Rotrv: out << "    " << gpr_write(d.rd, mode) << "std::rotr(" << reg(d.rt) << ", static_cast<int>(" << reg(d.rs) << " & 31u)));\n"; break;
    case psprecomp::OpcodeKind::Clz:
        out << "    " << gpr_write(d.rd, mode) << "static_cast<std::uint32_t>(std::countl_zero(" << reg(d.rs) << ")));\n";
        break;
    case psprecomp::OpcodeKind::Clo:
        out << "    " << gpr_write(d.rd, mode) << "static_cast<std::uint32_t>(std::countl_one(" << reg(d.rs) << ")));\n";
        break;
    case psprecomp::OpcodeKind::Ext: {
        const std::uint32_t size = d.rd + 1u;
        const std::uint32_t mask = size == 32u ? 0xFFFFFFFFu : ((1u << size) - 1u);
        out << "    " << gpr_write(d.rt, mode) << "(" << reg(d.rs) << " >> " << d.sa << "u) & " << psprecomp::hex32(mask) << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Ins: {
        const std::uint32_t size = d.rd >= d.sa ? d.rd - d.sa + 1u : 0u;
        const std::uint32_t source_mask = size == 32u ? 0xFFFFFFFFu : (size == 0u ? 0u : ((1u << size) - 1u));
        const std::uint32_t destination_mask = source_mask << d.sa;
        out << "    " << gpr_write(d.rt, mode) << "(" << reg(d.rt) << " & ~" << psprecomp::hex32(destination_mask)
            << "u) | ((" << reg(d.rs) << " & " << psprecomp::hex32(source_mask) << "u) << " << d.sa << "u));\n";
        break;
    }
    case psprecomp::OpcodeKind::Seb:
        out << "    " << gpr_write(d.rd, mode) << "static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(" << reg(d.rt) << "))));\n";
        break;
    case psprecomp::OpcodeKind::Seh:
        out << "    " << gpr_write(d.rd, mode) << "static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(" << reg(d.rt) << "))));\n";
        break;
    case psprecomp::OpcodeKind::Bitrev:
        out << "    " << gpr_write(d.rd, mode) << "[](std::uint32_t value) { "
               "value = ((value >> 1u) & 0x55555555u) | ((value & 0x55555555u) << 1u); "
               "value = ((value >> 2u) & 0x33333333u) | ((value & 0x33333333u) << 2u); "
               "value = ((value >> 4u) & 0x0F0F0F0Fu) | ((value & 0x0F0F0F0Fu) << 4u); "
               "value = ((value >> 8u) & 0x00FF00FFu) | ((value & 0x00FF00FFu) << 8u); "
               "return (value >> 16u) | (value << 16u); }(" << reg(d.rt) << "));\n";
        break;
    case psprecomp::OpcodeKind::Wsbh:
        out << "    " << gpr_write(d.rd, mode) << "((" << reg(d.rt) << " & 0x00FF00FFu) << 8u) | ((" << reg(d.rt) << " & 0xFF00FF00u) >> 8u));\n";
        break;
    case psprecomp::OpcodeKind::Wsbw:
        out << "    " << gpr_write(d.rd, mode) << "((" << reg(d.rt) << " & 0x000000FFu) << 24u) | ((" << reg(d.rt) << " & 0x0000FF00u) << 8u) | ((" << reg(d.rt) << " & 0x00FF0000u) >> 8u) | ((" << reg(d.rt) << " & 0xFF000000u) >> 24u));\n";
        break;
    case psprecomp::OpcodeKind::Lw: out << "    " << gpr_write(d.rt, mode) << "rt.memory().aot_load32(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << ")));\n"; break;
    case psprecomp::OpcodeKind::Lwl: out << "    " << gpr_write(d.rt, mode) << "rt.memory().aot_load_word_left(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), " << reg(d.rt) << "));\n"; break;
    case psprecomp::OpcodeKind::Lwr: out << "    " << gpr_write(d.rt, mode) << "rt.memory().aot_load_word_right(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), " << reg(d.rt) << "));\n"; break;
    case psprecomp::OpcodeKind::Sw: out << "    rt.memory().aot_store32(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Swl: out << "    rt.memory().aot_store_word_left(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Swr: out << "    rt.memory().aot_store_word_right(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Lh: out << "    " << gpr_write(d.rt, mode) << "static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(rt.memory().aot_load16(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "))))));\n"; break;
    case psprecomp::OpcodeKind::Lhu: out << "    " << gpr_write(d.rt, mode) << "rt.memory().aot_load16(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << ")));\n"; break;
    case psprecomp::OpcodeKind::Sh: out << "    rt.memory().aot_store16(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), static_cast<std::uint16_t>(" << reg(d.rt) << "));\n"; break;
    case psprecomp::OpcodeKind::Lb: out << "    " << gpr_write(d.rt, mode) << "static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(rt.memory().aot_load8(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "))))));\n"; break;
    case psprecomp::OpcodeKind::Lbu: out << "    " << gpr_write(d.rt, mode) << "rt.memory().aot_load8(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << ")));\n"; break;
    case psprecomp::OpcodeKind::Sb: out << "    rt.memory().aot_store8(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), static_cast<std::uint8_t>(" << reg(d.rt) << "));\n"; break;
    case psprecomp::OpcodeKind::Lwc1: out << "    ctx.fpr[" << d.rt << "] = std::bit_cast<float>(rt.memory().aot_load32(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << ")));\n"; break;
    case psprecomp::OpcodeKind::Swc1: out << "    rt.memory().aot_store32(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), std::bit_cast<std::uint32_t>(ctx.fpr[" << d.rt << "]));\n"; break;
    case psprecomp::OpcodeKind::Mfhi: out << "    " << gpr_write(d.rd, mode) << "ctx.hi);\n"; break;
    case psprecomp::OpcodeKind::Mflo: out << "    " << gpr_write(d.rd, mode) << "ctx.lo);\n"; break;
    case psprecomp::OpcodeKind::Mthi: out << "    ctx.hi = " << reg(d.rs) << ";\n"; break;
    case psprecomp::OpcodeKind::Mtlo: out << "    ctx.lo = " << reg(d.rs) << ";\n"; break;
    case psprecomp::OpcodeKind::Mult:
        out << "    { const std::int64_t product = static_cast<std::int64_t>(static_cast<std::int32_t>(" << reg(d.rs) << ")) * "
            << "static_cast<std::int64_t>(static_cast<std::int32_t>(" << reg(d.rt) << ")); "
            << "ctx.lo = static_cast<std::uint32_t>(product); ctx.hi = static_cast<std::uint32_t>(static_cast<std::uint64_t>(product) >> 32u); }\n";
        break;
    case psprecomp::OpcodeKind::Multu:
        out << "    { const std::uint64_t product = static_cast<std::uint64_t>(" << reg(d.rs) << ") * static_cast<std::uint64_t>(" << reg(d.rt) << "); "
            << "ctx.lo = static_cast<std::uint32_t>(product); ctx.hi = static_cast<std::uint32_t>(product >> 32u); }\n";
        break;
    case psprecomp::OpcodeKind::Div:
        // $zero is emitted as a literal 0u.  If it is also the divisor, do not
        // emit a syntactically present / or % expression at all: MSVC diagnoses
        // division by a compile-time zero even when it sits behind an ordinary
        // `if (divisor == 0)` guard.  This is also cheaper and exactly matches
        // Allegrex/MIPS divide-by-zero HI/LO semantics.
        if (d.rt == 0u) {
            out << "    { const std::int32_t dividend = static_cast<std::int32_t>(" << reg(d.rs) << "); "
                << "ctx.lo = dividend >= 0 ? 0xFFFFFFFFu : 1u; "
                << "ctx.hi = static_cast<std::uint32_t>(dividend); }\n";
        } else {
            out << "    { const std::int32_t dividend = static_cast<std::int32_t>(" << reg(d.rs) << "); "
                << "const std::int32_t divisor = static_cast<std::int32_t>(" << reg(d.rt) << "); "
                << "if (divisor == 0) { ctx.lo = dividend >= 0 ? 0xFFFFFFFFu : 1u; ctx.hi = static_cast<std::uint32_t>(dividend); } "
                << "else if (dividend == static_cast<std::int32_t>(0x80000000u) && divisor == -1) { ctx.lo = 0x80000000u; ctx.hi = 0u; } "
                << "else { ctx.lo = static_cast<std::uint32_t>(dividend / divisor); ctx.hi = static_cast<std::uint32_t>(dividend % divisor); } }\n";
        }
        break;
    case psprecomp::OpcodeKind::Divu:
        if (d.rt == 0u) {
            out << "    { const std::uint32_t dividend = " << reg(d.rs) << "; "
                << "ctx.lo = dividend <= 0xFFFFu ? 0xFFFFu : 0xFFFFFFFFu; ctx.hi = dividend; }\n";
        } else {
            out << "    { const std::uint32_t dividend = " << reg(d.rs) << "; const std::uint32_t divisor = " << reg(d.rt) << "; "
                << "if (divisor == 0u) { ctx.lo = dividend <= 0xFFFFu ? 0xFFFFu : 0xFFFFFFFFu; ctx.hi = dividend; } "
                << "else { ctx.lo = dividend / divisor; ctx.hi = dividend % divisor; } }\n";
        }
        break;
    case psprecomp::OpcodeKind::Madd:
    case psprecomp::OpcodeKind::Msub:
        // P3P3DS: signed 32x32 product, unsigned HI:LO accumulation (#12).
        out << "    { const std::int64_t product = static_cast<std::int64_t>(static_cast<std::int32_t>(" << reg(d.rs)
            << ")) * static_cast<std::int32_t>(" << reg(d.rt) << "); "
            << "const std::uint64_t acc = ((static_cast<std::uint64_t>(ctx.hi) << 32u) | ctx.lo) "
            << (d.kind == psprecomp::OpcodeKind::Madd ? "+" : "-") << " static_cast<std::uint64_t>(product); "
            << "ctx.lo = static_cast<std::uint32_t>(acc); ctx.hi = static_cast<std::uint32_t>(acc >> 32u); }\n";
        break;
    case psprecomp::OpcodeKind::Maddu:
        out << "    { const std::uint64_t acc = ((static_cast<std::uint64_t>(ctx.hi) << 32u) | static_cast<std::uint64_t>(ctx.lo)) + "
            << "static_cast<std::uint64_t>(" << reg(d.rs) << ") * static_cast<std::uint64_t>(" << reg(d.rt) << "); "
            << "ctx.lo = static_cast<std::uint32_t>(acc); ctx.hi = static_cast<std::uint32_t>(acc >> 32u); }\n";
        break;
    case psprecomp::OpcodeKind::Msubu:
        out << "    { const std::uint64_t acc = ((static_cast<std::uint64_t>(ctx.hi) << 32u) | static_cast<std::uint64_t>(ctx.lo)) - "
            << "static_cast<std::uint64_t>(" << reg(d.rs) << ") * static_cast<std::uint64_t>(" << reg(d.rt) << "); "
            << "ctx.lo = static_cast<std::uint32_t>(acc); ctx.hi = static_cast<std::uint32_t>(acc >> 32u); }\n";
        break;
    case psprecomp::OpcodeKind::Mfc1:
        out << "    " << gpr_write(d.rt, mode) << "std::bit_cast<std::uint32_t>(ctx.fpr[" << d.rd << "]));\n";
        break;
    case psprecomp::OpcodeKind::Mtc1:
        out << "    ctx.fpr[" << d.rd << "] = std::bit_cast<float>(" << reg(d.rt) << ");\n";
        break;
    case psprecomp::OpcodeKind::Cfc1:
        if (d.rd == 31u) out << "    " << gpr_write(d.rt, mode) << "ctx.fcr31);\n";
        else out << "    rt.unsupported(" << psprecomp::hex32(pc) << "u, " << psprecomp::hex32(d.word) << "u, \"unsupported CFC1 control register\"); return;\n";
        break;
    case psprecomp::OpcodeKind::Ctc1:
        if (d.rd == 31u) out << "    ctx.fcr31 = " << reg(d.rt) << " & 0x0181FFFFu;\n";
        else out << "    rt.unsupported(" << psprecomp::hex32(pc) << "u, " << psprecomp::hex32(d.word) << "u, \"unsupported CTC1 control register\"); return;\n";
        break;
    case psprecomp::OpcodeKind::AddS:
        out << "    ctx.fpr[" << d.sa << "] = AllegrexContext::fpu_add(ctx.fpr[" << d.rd << "], ctx.fpr[" << d.rt << "]);\n";
        break;
    case psprecomp::OpcodeKind::SubS:
        out << "    ctx.fpr[" << d.sa << "] = AllegrexContext::fpu_sub(ctx.fpr[" << d.rd << "], ctx.fpr[" << d.rt << "]);\n";
        break;
    case psprecomp::OpcodeKind::MulS:
        // P3P3DS: the NaN rules of ADD/SUB/MUL/DIV/SQRT.S live in
        // AllegrexContext::fpu_result; the New 3DS build has no check.
        out << "    ctx.fpr[" << d.sa << "] = AllegrexContext::fpu_mul(ctx.fpr[" << d.rd << "], ctx.fpr[" << d.rt << "]);\n";
        break;
    case psprecomp::OpcodeKind::DivS:
        out << "    ctx.fpr[" << d.sa << "] = AllegrexContext::fpu_div(ctx.fpr[" << d.rd << "], ctx.fpr[" << d.rt << "]);\n";
        break;
    case psprecomp::OpcodeKind::SqrtS:
        out << "    ctx.fpr[" << d.sa << "] = AllegrexContext::fpu_sqrt(ctx.fpr[" << d.rd << "]);\n";
        break;
    case psprecomp::OpcodeKind::AbsS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpr_bits(" << d.rd << ") & 0x7FFFFFFFu);\n";
        break;
    case psprecomp::OpcodeKind::MovS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpr_bits(" << d.rd << "));\n";
        break;
    case psprecomp::OpcodeKind::NegS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpr_bits(" << d.rd << ") ^ 0x80000000u);\n";
        break;
    case psprecomp::OpcodeKind::RoundWS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpu_float_to_word(ctx.fpr[" << d.rd << "], 0u));\n";
        break;
    case psprecomp::OpcodeKind::TruncWS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpu_float_to_word(ctx.fpr[" << d.rd << "], 1u));\n";
        break;
    case psprecomp::OpcodeKind::CeilWS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpu_float_to_word(ctx.fpr[" << d.rd << "], 2u));\n";
        break;
    case psprecomp::OpcodeKind::FloorWS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpu_float_to_word(ctx.fpr[" << d.rd << "], 3u));\n";
        break;
    case psprecomp::OpcodeKind::CvtWS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpu_float_to_word(ctx.fpr[" << d.rd << "], 4u));\n";
        break;
    case psprecomp::OpcodeKind::CvtSW:
        out << "    ctx.fpr[" << d.sa << "] = static_cast<float>(static_cast<std::int32_t>(ctx.fpr_bits(" << d.rd << ")));\n";
        break;
    case psprecomp::OpcodeKind::FpuCompare: {
        const std::uint32_t condition = d.word & 0xFu;
        const std::string fs = "ctx.fpr[" + std::to_string(d.rd) + "]";
        const std::string ft = "ctx.fpr[" + std::to_string(d.rt) + "]";
        const std::string unordered = "(std::isnan(" + fs + ") || std::isnan(" + ft + "))";
        std::string expression;
        switch (condition) {
        case 0u: case 8u: expression = "false"; break;
        case 1u: case 9u: expression = unordered; break;
        case 2u: case 10u: expression = "(!" + unordered + " && " + fs + " == " + ft + ")"; break;
        case 3u: case 11u: expression = "(" + unordered + " || " + fs + " == " + ft + ")"; break;
        case 4u: case 12u: expression = "(" + fs + " < " + ft + ")"; break;
        case 5u: case 13u: expression = "(" + unordered + " || " + fs + " < " + ft + ")"; break;
        case 6u: case 14u: expression = "(" + fs + " <= " + ft + ")"; break;
        default: expression = "(" + unordered + " || " + fs + " <= " + ft + ")"; break;
        }
        out << "    ctx.set_fpu_condition(" << expression << ");\n";
        break;
    }
    case psprecomp::OpcodeKind::Vflush:
        if ((d.word & 0xFFFF0000u) == 0xFFFF0000u) {
            out << "    // vflush: architectural no-op that retains VFPU prefixes\n";
        } else {
            out << "    ctx.eat_vfpu_prefixes(); // VFPU sync/no-op consumes prefixes\n";
        }
        break;
    case psprecomp::OpcodeKind::Vpfx: {
        const std::uint32_t control = (d.word >> 24u) & 3u;
        std::uint32_t data = d.word & 0x000FFFFFu;
        if (control == 2u) data &= 0x00000FFFu;
        out << "    ctx.vfpu_ctrl[" << control << "u] = " << psprecomp::hex32(data) << "u;\n";
        break;
    }
    case psprecomp::OpcodeKind::Viim: {
        const std::uint32_t destination = (d.word >> 16u) & 0x7Fu;
        const std::int32_t immediate = static_cast<std::int16_t>(d.word & 0xFFFFu);
        out << "    { const float vfpu_value[1]{static_cast<float>(" << immediate << ")};\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_value, " << destination << "u, 1u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vfim: {
        const std::uint32_t destination = (d.word >> 16u) & 0x7Fu;
        const std::uint32_t half = d.word & 0xFFFFu;
        out << "    { const std::uint16_t vfpu_half = " << half << "u;\n"
            << "      const std::uint32_t vfpu_sign = static_cast<std::uint32_t>(vfpu_half & 0x8000u) << 16u;\n"
            << "      std::uint32_t vfpu_exponent = (vfpu_half >> 10u) & 0x1Fu;\n"
            << "      std::uint32_t vfpu_mantissa = vfpu_half & 0x03FFu;\n"
            << "      std::uint32_t vfpu_bits = 0u;\n"
            << "      if (vfpu_exponent == 0u) {\n"
            << "        if (vfpu_mantissa == 0u) vfpu_bits = vfpu_sign;\n"
            << "        else {\n"
            << "          std::uint32_t shift = 0u;\n"
            << "          while ((vfpu_mantissa & 0x0400u) == 0u) { vfpu_mantissa <<= 1u; ++shift; }\n"
            << "          vfpu_mantissa &= 0x03FFu;\n"
            << "          vfpu_bits = vfpu_sign | ((113u - shift) << 23u) | (vfpu_mantissa << 13u);\n"
            << "        }\n"
            << "      } else if (vfpu_exponent == 31u) {\n"
            << "        vfpu_bits = vfpu_sign | 0x7F800000u | (vfpu_mantissa << 13u);\n"
            << "      } else {\n"
            << "        vfpu_bits = vfpu_sign | ((vfpu_exponent + 112u) << 23u) | (vfpu_mantissa << 13u);\n"
            << "      }\n"
            << "      const float vfpu_value[1]{std::bit_cast<float>(vfpu_bits)};\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_value, " << destination << "u, 1u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vf2h: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vf2h(" << destination << "u, " << source << "u, "
            << length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vh2f: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t source_length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vh2f(" << destination << "u, " << source << "u, "
            << source_length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vf2i: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t immediate = (d.word >> 16u) & 31u;
        const std::uint32_t mode = (d.word >> 21u) & 31u;
        out << "    { float vfpu_s[4]{}; std::int32_t vfpu_d[4]{};\n"
            << "      ctx.read_vfpu_vector(vfpu_s, " << source << "u, " << length << "u);\n"
            << "      ctx.apply_vfpu_source_prefix(vfpu_s, " << length << "u, 0u);\n"
            << "      const float vfpu_scale = std::ldexp(1.0f, static_cast<int>(" << immediate << "u));\n"
            << "      for (std::uint32_t vfpu_i = 0; vfpu_i < " << length << "u; ++vfpu_i) {\n"
            << "        if (std::isnan(vfpu_s[vfpu_i])) { vfpu_d[vfpu_i] = std::numeric_limits<std::int32_t>::max(); continue; }\n"
            << "        const double vfpu_scaled = static_cast<double>(vfpu_s[vfpu_i] * vfpu_scale);\n"
            << "        if (vfpu_scaled > static_cast<double>(std::numeric_limits<std::int32_t>::max())) vfpu_d[vfpu_i] = std::numeric_limits<std::int32_t>::max();\n"
            << "        else if (vfpu_scaled <= static_cast<double>(std::numeric_limits<std::int32_t>::min())) vfpu_d[vfpu_i] = std::numeric_limits<std::int32_t>::min();\n"
            << "        else { double vfpu_rounded = 0.0;\n"
            << "          switch (" << mode << "u) {\n"
            << "          case 16u: vfpu_rounded = psprecomp::AllegrexContext::round_ties_to_even(vfpu_scaled); break;\n"
            << "          case 17u: vfpu_rounded = std::trunc(vfpu_scaled); break;\n"
            << "          case 18u: vfpu_rounded = std::ceil(vfpu_scaled); break;\n"
            << "          default: vfpu_rounded = std::floor(vfpu_scaled); break;\n"
            << "          }\n"
            << "          vfpu_d[vfpu_i] = static_cast<std::int32_t>(vfpu_rounded);\n"
            << "        }\n"
            << "      }\n"
            << "      const std::uint32_t vfpu_destination_prefix = ctx.vfpu_ctrl[2];\n"
            << "      for (std::uint32_t vfpu_i = 0; vfpu_i < " << length << "u; ++vfpu_i) {\n"
            << "        if (((vfpu_destination_prefix >> (8u + vfpu_i)) & 1u) == 0u)\n"
            << "          ctx.vfpu[psprecomp::AllegrexContext::vfpu_vector_lane_index(" << destination << "u, " << length << "u, vfpu_i)] = std::bit_cast<float>(static_cast<std::uint32_t>(vfpu_d[vfpu_i]));\n"
            << "      }\n"
            << "      ctx.eat_vfpu_prefixes(); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vi2f: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t immediate = (d.word >> 16u) & 31u;
        out << "    { float vfpu_s[4]{}, vfpu_d[4]{};\n"
            << "      ctx.read_vfpu_vector(vfpu_s, " << source << "u, " << length << "u);\n"
            << "      ctx.apply_vfpu_source_prefix(vfpu_s, " << length << "u, 0u);\n"
            << "      const float vfpu_scale = std::ldexp(1.0f, -static_cast<int>(" << immediate << "u));\n"
            << "      for (std::uint32_t vfpu_i = 0; vfpu_i < " << length << "u; ++vfpu_i) {\n"
            << "        const auto vfpu_integer = static_cast<std::int32_t>(std::bit_cast<std::uint32_t>(vfpu_s[vfpu_i]));\n"
            << "        vfpu_d[vfpu_i] = static_cast<float>(vfpu_integer) * vfpu_scale;\n"
            << "      }\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_d, " << destination << "u, " << length << "u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vx2i: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t source_length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t operation = (d.word >> 16u) & 3u;
        out << "    ctx.execute_vfpu_vx2i(" << destination << "u, " << source << "u, "
            << source_length << "u, " << operation << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Mtv:
        out << "    ctx.set_vfpu_scalar_bits(" << (d.word & 0xFFu) << "u, " << reg(d.rt) << ");\n";
        break;
    case psprecomp::OpcodeKind::Mfv:
        out << "    " << gpr_write(d.rt, mode) << "ctx.vfpu_scalar_bits(" << (d.word & 0xFFu) << "u));\n";
        break;
    case psprecomp::OpcodeKind::VmidT: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t side = size_code + 1u;
        out << "    ctx.execute_vfpu_matrix_init(" << (d.word & 0x7Fu) << "u, " << side << "u, 3u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vmmov: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t side = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vmmov(" << destination << "u, " << source << "u, "
            << side << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::VfpuMatrixInit: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t side = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t operation = (d.word >> 16u) & 15u;
        out << "    ctx.execute_vfpu_matrix_init(" << destination << "u, " << side << "u, "
            << operation << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vidt: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t offset_mask = length >= 3u ? 3u : 1u;
        const std::uint32_t one_lane = destination & offset_mask;
        out << "    { float vfpu_value[4]{}; vfpu_value[" << one_lane << "u] = 1.0f;\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_value, " << destination
            << "u, " << length << "u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vtfm: {
        const std::uint32_t side = ((d.word >> 23u) & 3u) + 1u;
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t input_length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        out << "    { float vfpu_matrix[16]{}, vfpu_target_raw[4]{}, vfpu_target[4]{}, vfpu_result[4]{};\n"
            << "      ctx.read_vfpu_matrix(vfpu_matrix, " << source << "u, " << side << "u);\n"
            << "      ctx.read_vfpu_vector(vfpu_target_raw, " << target << "u, " << side << "u);\n"
            << "      constexpr std::uint32_t vfpu_side = " << side << "u;\n"
            << "      constexpr std::uint32_t vfpu_input_length = " << input_length << "u;\n"
            << "      for (std::uint32_t i = 0; i < 4u; ++i) vfpu_target[i] = i < vfpu_input_length ? vfpu_target_raw[i] : 0.0f;\n"
            << "      if (vfpu_side - 1u >= vfpu_input_length) vfpu_target[vfpu_side - 1u] = 1.0f;\n"
            << "      for (std::uint32_t row = 0; row + 1u < vfpu_side; ++row) {\n"
            << "        float sum = 0.0f;\n"
            << "        for (std::uint32_t column = 0; column < vfpu_side; ++column) sum += vfpu_matrix[row * 4u + column] * vfpu_target[column];\n"
            << "        vfpu_result[row] = sum;\n"
            << "      }\n"
            << "      float vfpu_final_row[4]{vfpu_matrix[(vfpu_side - 1u) * 4u + 0u], vfpu_matrix[(vfpu_side - 1u) * 4u + 1u],\n"
            << "                              vfpu_matrix[(vfpu_side - 1u) * 4u + 2u], vfpu_matrix[(vfpu_side - 1u) * 4u + 3u]};\n"
            << "      ctx.apply_vfpu_source_prefix(vfpu_final_row, 4u, 0u);\n"
            << "      ctx.apply_vfpu_source_prefix(vfpu_target, 4u, 1u);\n"
            << "      for (std::uint32_t column = 0; column < 4u; ++column) vfpu_result[vfpu_side - 1u] += vfpu_final_row[column] * vfpu_target[column];\n"
            << "      const std::uint32_t vfpu_destination_prefix = ctx.vfpu_ctrl[2];\n"
            << "      const std::uint32_t vfpu_last_lane = vfpu_side - 1u;\n"
            << "      ctx.vfpu_ctrl[2] = ((vfpu_destination_prefix & (1u << 8u)) << vfpu_last_lane) |\n"
            << "                         ((vfpu_destination_prefix & 3u) << (vfpu_last_lane * 2u));\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_result, " << destination << "u, vfpu_side); }\n";
        break;
    }
    case psprecomp::OpcodeKind::VfpuVectorInit: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const bool one = (((d.word >> 16u) & 31u) == 7u);
        out << "    { float vfpu_value[4]{" << (one ? "1.0f, 1.0f, 1.0f, 1.0f" : "") << "};\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_value, " << destination
            << "u, " << length << "u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vmmul: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t side = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        // P3P3DS: compile-time register mapping, unrolled (same sum order).
        out << "    ctx.execute_vfpu_vmmul_ct<" << destination << "u, " << source << "u, "
            << target << "u, " << side << "u>();\n";
        break;
    }
    case psprecomp::OpcodeKind::Vmscl: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t side = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vmscl(" << destination << "u, " << source << "u, "
            << target << "u, " << side << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vrot: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t immediate = (d.word >> 16u) & 31u;
        out << "    ctx.execute_vfpu_vrot(" << destination << "u, " << source << "u, "
            << length << "u, " << immediate << "u);\n";
        break;
    }
    // P3P3DS: VFPU operations implemented as AllegrexContext helpers.
    case psprecomp::OpcodeKind::VfpuCross:
        out << "    ctx.execute_vfpu_vcrs(" << (d.word & 0x7Fu) << "u, " << ((d.word >> 8u) & 0x7Fu) << "u, "
            << ((d.word >> 16u) & 0x7Fu) << "u);\n";
        break;
    case psprecomp::OpcodeKind::VfpuButterfly1:
    case psprecomp::OpcodeKind::VfpuSign:
    case psprecomp::OpcodeKind::VfpuSocp: {
        const std::uint32_t length = (((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u)) + 1u;
        const char *helper = d.kind == psprecomp::OpcodeKind::VfpuButterfly1 ? "execute_vfpu_vbfy1"
                           : d.kind == psprecomp::OpcodeKind::VfpuSign ? "execute_vfpu_vsgn" : "execute_vfpu_vsocp";
        out << "    ctx." << helper << "(" << (d.word & 0x7Fu) << "u, " << ((d.word >> 8u) & 0x7Fu) << "u, "
            << length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::VfpuI2uc:
        out << "    ctx.execute_vfpu_vi2uc(" << (d.word & 0x7Fu) << "u, " << ((d.word >> 8u) & 0x7Fu) << "u);\n";
        break;
    case psprecomp::OpcodeKind::Vocp: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vocp(" << destination << "u, " << source << "u, "
            << length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::VfpuHorizontal: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const bool average = ((d.word >> 16u) & 31u) == 7u;
        out << "    ctx.execute_vfpu_horizontal(" << destination << "u, " << source << "u, "
            << length << "u, " << (average ? "true" : "false") << ");\n";
        break;
    }
    case psprecomp::OpcodeKind::VfpuVec3: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        const std::uint32_t major = d.word >> 26u;
        const std::uint32_t operation = major == 0x19u ? 2u : ((d.word >> 23u) & 7u);
        const char *expression = operation == 0u ? "vfpu_s[i] + vfpu_t[i]"
                               : operation == 1u ? "vfpu_s[i] - vfpu_t[i]"
                               : operation == 2u ? "vfpu_s[i] * vfpu_t[i]"
                                                 : "vfpu_s[i] / vfpu_t[i]";
        out << "    { float vfpu_s[4]{}, vfpu_t[4]{}, vfpu_d[4]{};\n"
            << "      ctx.read_vfpu_vector_with_source_prefix(vfpu_s, " << source << "u, " << length << "u, 0u);\n"
            << "      ctx.read_vfpu_vector_with_source_prefix(vfpu_t, " << target << "u, " << length << "u, 1u);\n"
            << "      for (std::uint32_t i = 0; i < " << length << "u; ++i) vfpu_d[i] = " << expression << ";\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_d, " << destination << "u, " << length << "u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vdot: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vdot(" << destination << "u, " << source << "u, "
            << target << "u, " << length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vhdp: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vhdp(" << destination << "u, " << source << "u, "
            << target << "u, " << length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::VcrossQuat: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        out << "    ctx.execute_vfpu_cross_quat(" << destination << "u, " << source << "u, "
            << target << "u, " << length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vminmax: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        const bool maximum = ((d.word >> 23u) & 7u) == 3u;
        out << "    ctx.execute_vfpu_vminmax(" << destination << "u, " << source << "u, "
            << target << "u, " << length << "u, " << (maximum ? "true" : "false") << ");\n";
        break;
    }
    case psprecomp::OpcodeKind::VfpuCompare3: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        const std::uint32_t operation = (d.word >> 23u) & 7u;
        out << "    ctx.execute_vfpu_compare3(" << destination << "u, " << source << "u, "
            << target << "u, " << length << "u, " << operation << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vcmp: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        const std::uint32_t condition = d.word & 15u;
        out << "    ctx.execute_vfpu_vcmp(" << source << "u, " << target << "u, "
            << length << "u, " << condition << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vcmov: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t condition_index = (d.word >> 16u) & 7u;
        const bool move_if_false = ((d.word >> 19u) & 1u) != 0u;
        out << "    ctx.execute_vfpu_vcmov(" << destination << "u, " << source << "u, "
            << length << "u, " << condition_index << "u, "
            << (move_if_false ? "true" : "false") << ");\n";
        break;
    }
    case psprecomp::OpcodeKind::Vscl: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vscl(" << destination << "u, " << source << "u, "
            << target << "u, " << length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::VfpuUnary: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t operation = (d.word >> 16u) & 31u;
        std::string expression;
        switch (operation) {
        case 0u: expression = "vfpu_s[i]"; break;
        case 1u: expression = "std::fabs(vfpu_s[i])"; break;
        case 2u: expression = "-vfpu_s[i]"; break;
        case 4u: expression = "vfpu_s[i] <= 0.0f ? 0.0f : (vfpu_s[i] > 1.0f ? 1.0f : vfpu_s[i])"; break;
        case 5u: expression = "vfpu_s[i] < -1.0f ? -1.0f : (vfpu_s[i] > 1.0f ? 1.0f : vfpu_s[i])"; break;
        case 16u: expression = "1.0f / vfpu_s[i]"; break;
        case 17u: expression = "1.0f / std::sqrt(vfpu_s[i])"; break;
        case 18u: expression = "vfpu_sin(vfpu_s[i])"; break;
        case 19u: expression = "vfpu_cos(vfpu_s[i])"; break;
        case 20u: expression = "std::exp2(vfpu_s[i])"; break;
        case 21u: expression = "std::log2(vfpu_s[i])"; break;
        case 22u: expression = "std::fabs(std::sqrt(vfpu_s[i]))"; break;
        case 23u: expression = "std::asin(vfpu_s[i]) * 0.63661977236758134308f"; break;
        case 24u: expression = "-1.0f / vfpu_s[i]"; break;
        case 26u: expression = "vfpu_nsin(vfpu_s[i])"; break;
        default: expression = "1.0f / std::exp2(vfpu_s[i])"; break;
        }
        out << "    { float vfpu_s[4]{}, vfpu_d[4]{};\n"
            << "      ctx.read_vfpu_vector_with_source_prefix(vfpu_s, " << source << "u, " << length << "u, 0u);\n"
            << "      for (std::uint32_t i = 0; i < " << length << "u; ++i) vfpu_d[i] = " << expression << ";\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_d, " << destination << "u, " << length << "u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vcst: {
        static constexpr std::uint32_t constant_bits[32] = {
            0x00000000u, 0x7F7FFFFFu, 0x3FB504F3u, 0x3F3504F3u,
            0x3F906EBAu, 0x3F22F983u, 0x3EA2F983u, 0x3F490FDBu,
            0x3FC90FDBu, 0x40490FDBu, 0x402DF854u, 0x3FB8AA3Bu,
            0x3EDE5BD9u, 0x3F317218u, 0x40135D8Eu, 0x40C90FDBu,
            0x3F060A92u, 0x3E9A209Bu, 0x40549A78u, 0x3F5DB3D7u,
            0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
        };
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t selector = (d.word >> 16u) & 31u;
        const std::uint32_t destination = d.word & 0x7Fu;
        out << "    { const float vfpu_constant = std::bit_cast<float>("
            << psprecomp::hex32(constant_bits[selector]) << "u);\n"
            << "      const float vfpu_value[4]{vfpu_constant, vfpu_constant, vfpu_constant, vfpu_constant};\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_value, " << destination
            << "u, " << length << "u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Lvs: {
        const std::int32_t offset = static_cast<std::int16_t>(d.word & 0xFFFCu);
        const std::uint32_t scalar_register = ((d.word >> 16u) & 0x1Fu) | ((d.word & 3u) << 5u);
        out << "    ctx.set_vfpu_scalar_bits(" << scalar_register << "u, rt.memory().aot_load32("
            << reg(d.rs) << " + static_cast<std::uint32_t>(" << offset << ")));\n";
        break;
    }
    case psprecomp::OpcodeKind::Svs: {
        const std::int32_t offset = static_cast<std::int16_t>(d.word & 0xFFFCu);
        const std::uint32_t scalar_register = ((d.word >> 16u) & 0x1Fu) | ((d.word & 3u) << 5u);
        out << "    rt.memory().aot_store32(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << offset
            << "), ctx.vfpu_scalar_bits(" << scalar_register << "u));\n";
        break;
    }
    case psprecomp::OpcodeKind::Lvq: {
        const std::int32_t offset = static_cast<std::int16_t>(d.word & 0xFFFCu);
        const std::uint32_t vector_register = ((d.word >> 16u) & 0x1Fu) | ((d.word & 1u) << 5u);
        out << "    { const std::uint32_t vfpu_address = " << reg(d.rs) << " + static_cast<std::uint32_t>(" << offset << ");\n"
            << "      float vfpu_value[4];\n"
            << "      rt.memory().aot_loadq(vfpu_address, vfpu_value); // P3P3DS: one bounds check\n"
            << "      ctx.write_vfpu_vector(vfpu_value, " << vector_register << "u, 4u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Svq: {
        const std::int32_t offset = static_cast<std::int16_t>(d.word & 0xFFFCu);
        const std::uint32_t vector_register = ((d.word >> 16u) & 0x1Fu) | ((d.word & 1u) << 5u);
        out << "    { float vfpu_value[4]{}; ctx.read_vfpu_vector(vfpu_value, " << vector_register << "u, 4u);\n"
            << "      const std::uint32_t vfpu_address = " << reg(d.rs) << " + static_cast<std::uint32_t>(" << offset << ");\n"
            << "      rt.memory().aot_storeq(vfpu_address, vfpu_value); } // P3P3DS: one bounds check\n";
        break;
    }
    default:
        out << "    rt.unsupported(" << psprecomp::hex32(pc) << "u, " << psprecomp::hex32(d.word)
            << "u, \"" << cpp_escape(d.mnemonic) << " not lowered yet\"); return;\n";
        break;
    }
    return out.str();
}

bool is_branch(psprecomp::OpcodeKind kind) {
    using K = psprecomp::OpcodeKind;
    switch (kind) {
    case K::Beq: case K::Bne: case K::Beql: case K::Bnel:
    case K::Blez: case K::Bgtz: case K::Blezl: case K::Bgtzl:
    case K::Bltz: case K::Bgez: case K::Bltzl: case K::Bgezl:
    case K::Bltzal: case K::Bgezal: case K::Bltzall: case K::Bgezall:
    case K::Bc1f: case K::Bc1t: case K::Bc1fl: case K::Bc1tl:
    case K::Bvf: case K::Bvt: case K::Bvfl: case K::Bvtl:
        return true;
    default:
        return false;
    }
}

bool is_likely_branch(psprecomp::OpcodeKind kind) {
    using K = psprecomp::OpcodeKind;
    return kind == K::Beql || kind == K::Bnel || kind == K::Blezl || kind == K::Bgtzl ||
           kind == K::Bltzl || kind == K::Bgezl || kind == K::Bltzall || kind == K::Bgezall ||
           kind == K::Bc1fl || kind == K::Bc1tl || kind == K::Bvfl || kind == K::Bvtl;
}

bool is_link_branch(psprecomp::OpcodeKind kind) {
    using K = psprecomp::OpcodeKind;
    return kind == K::Bltzal || kind == K::Bgezal || kind == K::Bltzall || kind == K::Bgezall;
}

std::string branch_condition(const psprecomp::DecodedInstruction &d, GprMode mode = GprMode::Direct) {
    const auto reg = mode == GprMode::Local ? local_gpr : ::reg;
    using K = psprecomp::OpcodeKind;
    switch (d.kind) {
    case K::Beq: case K::Beql: return reg(d.rs) + " == " + reg(d.rt);
    case K::Bne: case K::Bnel: return reg(d.rs) + " != " + reg(d.rt);
    case K::Blez: case K::Blezl: return "static_cast<std::int32_t>(" + reg(d.rs) + ") <= 0";
    case K::Bgtz: case K::Bgtzl: return "static_cast<std::int32_t>(" + reg(d.rs) + ") > 0";
    case K::Bltz: case K::Bltzl: case K::Bltzal: case K::Bltzall:
        return "static_cast<std::int32_t>(" + reg(d.rs) + ") < 0";
    case K::Bgez: case K::Bgezl: case K::Bgezal: case K::Bgezall:
        return "static_cast<std::int32_t>(" + reg(d.rs) + ") >= 0";
    case K::Bc1f: case K::Bc1fl: return "!ctx.fpu_condition()";
    case K::Bc1t: case K::Bc1tl: return "ctx.fpu_condition()";
    case K::Bvf: case K::Bvfl: {
        const std::uint32_t condition_index = (d.word >> 18u) & 7u;
        return "((ctx.vfpu_ctrl[3] >> " + std::to_string(condition_index) + "u) & 1u) == 0u";
    }
    case K::Bvt: case K::Bvtl: {
        const std::uint32_t condition_index = (d.word >> 18u) & 7u;
        return "((ctx.vfpu_ctrl[3] >> " + std::to_string(condition_index) + "u) & 1u) != 0u";
    }
    default: return "false";
    }
}

std::string generated_unit_cpp_name(std::uint32_t unit) {
    std::ostringstream name;
    name << "recomp_unit_" << std::setfill('0') << std::setw(4) << unit;
    return name.str();
}

std::string generated_unit_cpp_entry_name(std::uint32_t unit) {
    return generated_unit_cpp_name(unit) + "_entry";
}

std::string direct_unit_chain_expression(
    std::uint32_t unit, std::uint32_t target,
    const std::map<std::uint32_t, std::uint16_t> *direct_entry_ids) {
    if (direct_entry_ids != nullptr) {
        const auto found = direct_entry_ids->find(target);
        if (found != direct_entry_ids->end() && found->second != 0u) {
            return "rt.invoke_chained_direct<&" + generated_unit_cpp_entry_name(unit) + ", " +
                std::to_string(unit) + "u, " + std::to_string(found->second) + "u, " +
                psprecomp::hex32(target) + "u>(ctx, &aot_mem_ref)";
        }
    }
    return "rt.invoke_chained_direct<&" + generated_unit_cpp_name(unit) + ", " +
        std::to_string(unit) + "u>(ctx, &aot_mem_ref)";
}

void emit_target(std::ostringstream &body, std::uint32_t target,
                 const std::set<std::uint32_t> &labels, const char *indent,
                 std::uint32_t executable_base = 0u,
                 std::uint32_t unit_span_bytes = 0u,
                 const std::map<std::uint32_t, std::uint16_t> *direct_entry_ids = nullptr,
                 const std::set<std::uint32_t> *import_stubs = nullptr,
                 bool fixed_tail_jump = false) {
    // Import registration replaces the code at the stub. The runtime can call
    // a marked import at the tail edge or leave its PC for outer dispatch.
    // Check before local labels so a jump cannot bypass the HLE wrapper.
    if (import_stubs != nullptr && import_stubs->contains(target)) {
        // P3P3DS: run the import here (Runtime::invoke_chained_import); a tail
        // call `j import` then continues at $ra like a `jr $ra`.
        body << indent << "ctx.pc = " << psprecomp::hex32(target) << "u;\n"
             << indent << "if (rt.invoke_chained_import(ctx)) { local_pc = ctx.pc; "
             << "if (++local_transfers < 2048u) { entry_id = 0u; goto LOCAL_DISPATCH; } }\n"
             << indent << "return;\n";
        return;
    }

    if (labels.contains(target)) {
        body << indent << "goto L_" << psprecomp::hex32(target).substr(2) << ";\n";
        return;
    }

    // A fixed-span AOT partition can split one guest CFG across neighbouring
    // C++ translation units. knows the destination bucket for every
    // fixed direct edge, so the common case bypasses Runtime's large per-PC
    // chain table and indexes the tiny unit table instead. A bucket containing
    // an import/HLE/host replacement is marked overridden at registration time
    // and invoke_chained_unit() falls back to the exact per-PC lookup there.
    // P3P3DS: only chain directly to a registered block entry. A target with no
    // entry id (data decoded as code, or past the last unit) would otherwise
    // name a non-existent unit and would not materialize ctx.pc.
    if (unit_span_bytes != 0u && target >= executable_base &&
        direct_entry_ids != nullptr && direct_entry_ids->contains(target)) {
        const std::uint32_t unit = (target - executable_base) / unit_span_bytes;
        body << indent << "(void)" << direct_unit_chain_expression(unit, target, direct_entry_ids)
             << "; return;\n";
    } else {
        body << indent << "ctx.pc = " << psprecomp::hex32(target)
             << "u; (void)rt.invoke_chained_call(ctx, &aot_mem_ref); return;\n";
    }
}


// P3P3DS: collapse the counted forward byte-copy idiom. The scalar block
// stays available for aliases that propagate bytes forward, bus/VRAM writes,
// watches, diagnostics, short copies, and invalid spans.
void emit_forward_byte_copy(std::ostringstream &body, const psprecomp::GuestMemory &memory,
                            const std::set<std::uint32_t> &instructions, std::uint32_t pc) {
    if (g_record_transfers) return;
    const auto load = memory.load32(pc);
    if ((load & 0xFC00FFFFu) != 0x90000000u) return; // lbu value,0(src)
    // The branch's delay slot is emitted with the branch, not as a block PC.
    for (unsigned i = 1; i < 5; ++i)
        if (!instructions.contains(pc + i * 4u)) return;
    if (!memory.contains(pc + 20u, 4u)) return;
    const auto field = [](std::uint32_t word, unsigned shift) { return (word >> shift) & 31u; };
    const auto src = field(load, 21), value = field(load, 16);
    const auto dec = memory.load32(pc + 4u), store = memory.load32(pc + 12u);
    const auto counter = field(dec, 16), dst = field(store, 21);
    if (src == 0u || value == 0u || counter == 0u || dst == 0u ||
        src == value || src == counter || src == dst || value == counter || value == dst || counter == dst) return;
    const auto addiu = [](unsigned reg, std::uint32_t imm) { return 0x24000000u | (reg << 21u) | (reg << 16u) | imm; };
    if (dec != addiu(counter, 0xFFFFu) || memory.load32(pc + 8u) != addiu(src, 1u) ||
        store != (0xA0000000u | (dst << 21u) | (value << 16u)) ||
        memory.load32(pc + 16u) != (0x1400FFFBu | (counter << 21u)) ||
        memory.load32(pc + 20u) != addiu(dst, 1u)) return;

    const auto reg = [](unsigned n) { return "ctx.gpr[" + std::to_string(n) + "]"; };
    body << "#if defined(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)\n"
         << "    if (!rt.frontier_diagnostics) {\n"
         << "        const std::uint32_t count = " << reg(counter) << ";\n"
         << "        const auto src = GuestMemory::canonical(" << reg(src) << ");\n"
         << "        const auto dst = GuestMemory::canonical(" << reg(dst) << ");\n"
         << "        constexpr std::uint32_t alias_end = GuestMemory::canonical(~0u) + 1u;\n"
         << "        if (count >= 16u && src >= GuestMemory::kPhysicalBase && dst >= GuestMemory::kPhysicalBase &&\n"
         << "            count <= alias_end - src && count <= alias_end - dst && (dst <= src || count <= dst - src)) {\n"
         << "            const auto *from = rt.memory().raw_pointer(src, count);\n"
         << "            auto *to = rt.memory().raw_pointer(dst, count);\n"
         << "            if (from && to) {\n"
         << "                " << reg(value) << " = from[count - 1u];\n"
         << "                std::memmove(to, from, count);\n"
         << "                " << reg(src) << " += count;\n"
         << "                " << reg(dst) << " += count;\n"
         << "                " << reg(counter) << " = 0u;\n"
         << "                goto L_" << psprecomp::hex32(pc + 24u).substr(2) << ";\n"
         << "            }\n"
         << "        }\n"
         << "    }\n"
         << "#endif\n";
}

// P3P3DS: accelerate the four-word copy loop sampled in the model loader.
// Leave the final iteration to the guest block to reproduce all live registers.
void emit_word_copy_loop(std::ostringstream &body, const psprecomp::GuestMemory &memory,
                         const std::set<std::uint32_t> &instructions, std::uint32_t pc) {
    if (g_record_transfers) return;
    const auto first = memory.load32(pc);
    const auto src = (first >> 21u) & 31u;
    if (src != 6u && src != 7u) return;
    const auto dst = 13u - src;
    const auto load = 0x8C000000u | (src << 21u);
    const auto store = 0xAC000000u | (dst << 21u);
    const std::uint32_t words[] = {
        load | 0x20000u, load | 0x30004u, load | 0x40008u, load | 0x5000Cu,
        store | 0x20000u, 0x24000010u | (src << 21u) | (src << 16u),
        0x24000010u | (dst << 21u) | (dst << 16u), store | 0x3FFF4u,
        store | 0x4FFF8u, 0x1408FFF6u | (src << 21u), store | 0x5FFFCu
    };
    if (first != words[0] || !memory.contains(pc, sizeof(words))) return;
    for (unsigned i = 1; i < 11; ++i)
        if ((i < 10 && !instructions.contains(pc + i * 4u)) ||
            memory.load32(pc + i * 4u) != words[i]) return;

    body << "#if defined(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)\n"
         << "    if (!rt.frontier_diagnostics) {\n"
         << "        auto &source = ctx.gpr[" << src << "], &dest = ctx.gpr[" << dst << "];\n"
         << "        const auto count = ctx.gpr[8] - source;\n"
         << "        const auto from = GuestMemory::canonical(source), to = GuestMemory::canonical(dest);\n"
         << "        constexpr auto limit = GuestMemory::canonical(~0u) + 1u;\n"
         << "        if (count >= 32u && !(count & 15u) && !((from | to) & 3u) &&\n"
         << "            from >= GuestMemory::kPhysicalBase && to >= GuestMemory::kPhysicalBase &&\n"
         << "            count <= limit - from && count <= limit - to && (to >= from ? to-from : from-to) >= count) {\n"
         << "            const auto *s = rt.memory().raw_pointer(from, count);\n"
         << "            auto *d = rt.memory().raw_pointer(to, count);\n"
         << "            if (s && d) {\n"
         << "                std::memcpy(d, s, count - 16u);\n"
         << "                source += count - 16u;\n"
         << "                dest += count - 16u;\n"
         << "            }\n"
         << "        }\n"
         << "    }\n#endif\n";
}

// P3P3DS: four complete little-endian unaligned word loads followed by four
// complete word stores. For aligned RAM each load pair reads one word twice,
// and each store pair writes it twice. Read all four words before any stores
// so overlapping source and destination keep their original semantics.
constexpr std::uint32_t kWordCopyPacketInstructions = 16u;
constexpr std::uint32_t kWordCopyPacketBytes = kWordCopyPacketInstructions * 4u;
bool emit_aligned_word_copy_packet(std::ostringstream &body, const psprecomp::GuestMemory &memory,
                                   const std::set<std::uint32_t> &instructions,
                                   const std::set<std::uint32_t> &entries, std::uint32_t pc, GprMode mode = GprMode::Direct) {
    if (g_record_transfers || pc > std::numeric_limits<std::uint32_t>::max() - kWordCopyPacketBytes)
        return false;
    const auto first = memory.load32(pc);
    if ((first & 0xFC00FFFFu) != 0x88000003u) return false; // lwl reg,3(src)

    for (std::uint32_t i = 1u; i < kWordCopyPacketInstructions; ++i) {
        const auto next = pc + i * 4u;
        if (!instructions.contains(next) || entries.contains(next)) return false;
    }

    const auto base = [](std::uint32_t word) { return (word >> 21u) & 31u; };
    const auto target = [](std::uint32_t word) { return (word >> 16u) & 31u; };
    const auto src = base(first);
    const auto dst = base(memory.load32(pc + 32u));
    if (src == 0u || dst == 0u || src == dst) return false;

    std::array<std::uint32_t, 4> scratch{};
    const auto encode = [](std::uint32_t opcode, std::uint32_t reg, std::uint32_t address, std::uint32_t offset) {
        return (opcode << 26u) | (address << 21u) | (reg << 16u) | offset;
    };
    for (std::uint32_t i = 0u; i < scratch.size(); ++i) {
        const auto offset = i * 4u;
        const auto load_left = memory.load32(pc + offset);
        const auto reg = target(load_left);
        const auto preceding = scratch.begin() + i;
        if (reg == 0u || reg == src || reg == dst ||
            std::find(scratch.begin(), preceding, reg) != preceding ||
            load_left != encode(0x22u, reg, src, offset + 3u) ||
            memory.load32(pc + 16u + offset) != encode(0x26u, reg, src, offset) ||
            memory.load32(pc + 32u + i * 8u) != encode(0x2Au, reg, dst, offset + 3u) ||
            memory.load32(pc + 36u + i * 8u) != encode(0x2Eu, reg, dst, offset))
            return false;
        scratch[i] = reg;
    }

    body << "    {\n"
         << "#if defined(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)\n"
         << "    const auto src = GuestMemory::canonical(ctx.gpr[" << src << "]);\n"
         << "    const auto dst = GuestMemory::canonical(ctx.gpr[" << dst << "]);\n"
         << "    constexpr auto canonical_ram_span = GuestMemory::canonical(~0u) - GuestMemory::kPhysicalBase + 1u;\n"
         << "    const auto memory_size = rt.memory().size();\n"
         << "    const auto ram_size = memory_size < canonical_ram_span ? memory_size : canonical_ram_span;\n"
         << "    if (!rt.frontier_diagnostics && ((src | dst) & 3u) == 0u && ram_size >= 16u &&\n"
         << "        src - GuestMemory::kPhysicalBase <= ram_size - 16u &&\n"
         << "        dst - GuestMemory::kPhysicalBase <= ram_size - 16u) {\n";
    for (std::uint32_t i = 0u; i < scratch.size(); ++i)
        body << "        ctx.gpr[" << scratch[i] << "] = aot_mem.aot_load32(src + " << i * 4u << "u);\n";
    for (std::uint32_t i = 0u; i < scratch.size(); ++i)
        body << "        aot_mem.aot_store32(dst + " << i * 4u << "u, ctx.gpr[" << scratch[i] << "]);\n";
    body << "    } else\n"
         << "#endif\n"
         << "    {\n";
    for (std::uint32_t i = 0u; i < kWordCopyPacketInstructions; ++i) {
        const auto address = pc + i * 4u;
        body << emit_regular(psprecomp::decode_allegrex(memory.load32(address)), address, mode);
    }
    body << "    }\n"
         << "    }\n";
    return true;
}

// A sequence of stack saves/restores often spends more time checking the
// same guest stack page than copying data. Keep every potential jump target
// and the scalar path for watchpoints, VRAM and partial memory faults.
std::uint32_t emit_stack_packet(std::ostringstream &body, const psprecomp::GuestMemory &memory,
                                const std::set<std::uint32_t> &instructions,
                                const std::set<std::uint32_t> &entries, std::uint32_t pc, GprMode mode = GprMode::Direct) {
    using K = psprecomp::OpcodeKind;
    if (g_record_transfers || g_stack_ranges.empty()) return 0;
    const auto range = g_stack_ranges.upper_bound(pc);
    if (range == g_stack_ranges.begin() || pc >= std::prev(range)->second) return 0;
    const auto end = std::prev(range)->second;
    std::vector<psprecomp::DecodedInstruction> words;
    bool load = false;
    int low = 32768, high = -32769;
    for (auto at = pc; at < end && instructions.contains(at); at += 4) {
        if (at != pc && entries.contains(at)) break;
        const auto d = psprecomp::decode_allegrex(memory.load32(at));
        const bool read = d.kind == K::Lw || d.kind == K::Lwc1;
        if (d.rs != 29 || (!read && d.kind != K::Sw && d.kind != K::Swc1) ||
            ((d.kind == K::Lw || d.kind == K::Sw) && d.rt == 0) ||
            (d.kind == K::Lw && d.rt == 29) ||
            (!words.empty() && read != load)) break;
        load = read;
        low = std::min(low, int(d.immediate));
        high = std::max(high, int(d.immediate));
        words.push_back(d);
    }
    if (words.size() < 4) return 0;
    body << "#if defined(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)\n"
         << "    { const auto base = GuestMemory::canonical(ctx.gpr[29] + static_cast<std::uint32_t>(" << low << "));\n"
         << "      auto *stack = base >= GuestMemory::kPhysicalBase ? rt.memory().raw_pointer(base, "
         << high - low + 4 << ") : nullptr;\n"
         << "      if (!rt.frontier_diagnostics && stack && std::endian::native == std::endian::little) {\n";
    for (std::size_t i = 0; i < words.size();) {
        // Adjacent stack words for adjacent registers become one memcpy.
        std::size_t j = i + 1;
        const int step = j < words.size() && words[j].immediate < words[i].immediate ? -1 : 1;
        while (j < words.size() && words[j].kind == words[i].kind &&
               int(words[j].rt) == int(words[j-1].rt) + step &&
               words[j].immediate == words[j-1].immediate + 4 * step) ++j;
        const auto &first = words[step < 0 ? j-1 : i];
        const std::string regs = (first.kind == K::Lw || first.kind == K::Sw ? "ctx.gpr" : "ctx.fpr")
            + std::string(".data() + ") + std::to_string(first.rt);
        const auto stack = "stack + " + std::to_string(first.immediate - low);
        body << "        std::memcpy(" << (load ? regs : stack) << ", " << (load ? stack : regs)
             << ", " << (j-i)*4 << ");\n";
        i = j;
    }
    body << "      } else\n#endif\n      {\n";
    for (std::size_t i = 0; i < words.size(); ++i) body << emit_regular(words[i], pc + 4u*i, mode);
    body << "      }\n#if defined(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)\n    }\n#endif\n";
    return static_cast<std::uint32_t>(words.size() * 4);
}

struct GeneratedFunctionInput {
    std::string name;
    std::uint32_t address{};
    std::set<std::uint32_t> instructions;
    std::set<std::uint32_t> entry_labels;
    std::uint32_t executable_base{};
    std::uint32_t unit_span_bytes{};
    const std::map<std::uint32_t, std::uint16_t> *direct_entry_ids{};
    const std::set<std::uint32_t> *import_stubs{};
    // P3P3DS: guest leaf functions emitted as standalone C++ functions
    // (leaf_XXXXXXXX, see classify_leaf); a fixed JAL to one calls it directly.
    const std::set<std::uint32_t> *leaves{};
};

// P3P3DS: whether emit_function_source writes the kEntryIds_ table for these
// entries. Its non-zero slots are exactly the entries; generate_auto registers from it.
bool uses_dense_dispatch(const std::set<std::uint32_t> &entry_labels) {
    constexpr std::uint64_t kMaximumDenseSlots = 8192u;
    return !entry_labels.empty() &&
        (static_cast<std::uint64_t>(*entry_labels.rbegin() - *entry_labels.begin()) / 4u + 1u) <= kMaximumDenseSlots;
}

std::string emit_function_source(const GeneratedFunctionInput &function,
                                 const psprecomp::GuestMemory &memory,
                                 const std::string &cpp_name, GprMode mode) {
    std::ostringstream body;

    // Unit entry dispatch.  A `switch (ctx.pc)` over several hundred sparse
    // guest addresses compiles to a branch tree, and every outer dispatch pays
    // for it.  When the entries fit a bounded window we emit a dense
    // offset -> contiguous id table instead, so the switch covers 1..N with no
    // holes and lowers to a single jump table: two loads and one indirect jump.
    // The guarded offset/alignment test keeps the accepted PC set identical to
    // the exact comparisons it replaces.
    const bool dense_dispatch = uses_dense_dispatch(function.entry_labels);
    const std::uint32_t dense_base = function.entry_labels.empty() ? 0u : *function.entry_labels.begin();
    const std::uint32_t dense_span = function.entry_labels.empty()
        ? 0u
        : (*function.entry_labels.rbegin() - dense_base) + 4u;
    const std::string table_name = "kEntryIds_" + cpp_name;

    if (dense_dispatch) {
        std::map<std::uint32_t, std::uint32_t> id_by_label;
        std::uint32_t next_id = 1u;
        for (const auto label : function.entry_labels) id_by_label[label] = next_id++;

        body << "static const std::uint16_t " << table_name << "[" << (dense_span / 4u) << "] = {";
        for (std::uint32_t offset = 0u; offset < dense_span; offset += 4u) {
            const auto found = id_by_label.find(dense_base + offset);
            if ((offset / 4u) % 32u == 0u) body << "\n   ";
            body << ' ' << (found != id_by_label.end() ? found->second : 0u) << ',';
        }
        body << "\n};\n";

        body << "void " << cpp_name << "_entry(Runtime &rt, AllegrexContext &ctx, std::uint16_t direct_entry_id, GuestMemory::AotFastView &aot_mem_ref) {\n"
             // P3P3DS: a local copy of the view (address never taken): guest stores through
             // uint8_t* cannot alias it, so its base and limits can stay in registers instead
             // of being reloaded after every store. Chained calls still get the shared view.
             << "    const GuestMemory::AotFastView aot_mem = aot_mem_ref;\n"
             << "    std::uint32_t jump_target = 0u;\n"
             << "    std::uint32_t local_transfers = 0u;\n"
             << "    std::uint32_t local_pc = ctx.pc;\n"
             << "    std::uint32_t entry_id = direct_entry_id;\n"
             << "LOCAL_DISPATCH:\n"
             << "    {\n"
             << "    if (entry_id == 0u) {\n"
             << "        const std::uint32_t entry_delta = local_pc - " << psprecomp::hex32(dense_base) << "u;\n"
             << "        entry_id = (entry_delta < " << dense_span
             << "u && (entry_delta & 3u) == 0u) ? " << table_name << "[entry_delta >> 2u] : 0u;\n"
             << "    }\n"
             << "    switch (entry_id) {\n";
        for (const auto label : function.entry_labels) {
            body << "    case " << id_by_label[label] << "u: goto L_"
                 << psprecomp::hex32(label).substr(2) << ";\n";
        }
        body << "    default:\n"
             << "        if (local_transfers == 0u) rt.unregistered_entry(ctx.pc); // P3P3DS: fallback-aware\n"
             // Local transfers advance local_pc without touching AllegrexContext.
             // Leaving the unit through this default arm hands control back to the
             // outer dispatcher, for which ctx.pc is the only statement of where to
             // resume -- so it must be materialized here.  Without this store the
             // dispatcher re-enters at the unit's original entry PC and executes
             // the wrong code.  local_transfers == 0u needs no store because no
             // local jump has happened yet and ctx.pc is still current.
             << "        else ctx.pc = local_pc;\n"
             << "        return;\n"
             << "    }\n"
             << "    }\n";
    } else {
        body << "void " << cpp_name << "_entry(Runtime &rt, AllegrexContext &ctx, std::uint16_t direct_entry_id, GuestMemory::AotFastView &aot_mem_ref) {\n"
             // P3P3DS: a local copy of the view (address never taken): guest stores through
             // uint8_t* cannot alias it, so its base and limits can stay in registers instead
             // of being reloaded after every store. Chained calls still get the shared view.
             << "    const GuestMemory::AotFastView aot_mem = aot_mem_ref;\n"
             << "    (void)direct_entry_id;\n"
             << "    std::uint32_t jump_target = 0u;\n"
             << "    std::uint32_t local_pc = ctx.pc;\n"
             << "    std::uint32_t local_transfers = 0u;\n"
             << "    std::uint32_t entry_id = 0u;\n"
             << "LOCAL_DISPATCH:\n"
             << "    switch (local_pc) {\n";
        for (const auto label : function.entry_labels) {
            body << "    case " << psprecomp::hex32(label) << "u: goto L_"
                 << psprecomp::hex32(label).substr(2) << ";\n";
        }
        body << "    default:\n"
             << "        if (local_transfers == 0u) rt.unregistered_entry(ctx.pc); // P3P3DS: fallback-aware\n"
             // Local transfers advance local_pc without touching AllegrexContext.
             // Leaving the unit through this default arm hands control back to the
             // outer dispatcher, for which ctx.pc is the only statement of where to
             // resume -- so it must be materialized here.  Without this store the
             // dispatcher re-enters at the unit's original entry PC and executes
             // the wrong code.  local_transfers == 0u needs no store because no
             // local jump has happened yet and ctx.pc is still current.
             << "        else ctx.pc = local_pc;\n"
             << "        return;\n"
             << "    }\n";
    }

    for (const auto block_start : function.entry_labels) {
        body << "L_" << psprecomp::hex32(block_start).substr(2) << ":\n";
        if (g_block_trace) body << "    psp_host_block = " << psprecomp::hex32(block_start) << "u;\n";
        if (const auto it = g_native_blocks.find(block_start); it != g_native_blocks.end() && !g_record_transfers)
            body << "#if defined(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)\n    " << it->second.loop.function
                 << "(rt, ctx);\n#endif\n";
        if (function.instructions.contains(block_start) && function.entry_labels.contains(block_start + 24u))
            emit_forward_byte_copy(body, memory, function.instructions, block_start);
        if (function.instructions.contains(block_start))
            emit_word_copy_loop(body, memory, function.instructions, block_start);
        std::uint32_t pc = block_start;
        while (function.instructions.contains(pc)) {
            if (pc != block_start && function.entry_labels.contains(pc)) {
                body << "    goto L_" << psprecomp::hex32(pc).substr(2) << ";\n";
                break;
            }

            const auto decoded = psprecomp::decode_allegrex(memory.load32(pc));
            if (decoded.has_delay_slot()) {
                const auto slot = psprecomp::decode_allegrex(memory.load32(pc + 4u));
                if (slot.is_control_flow()) {
                    body << "    rt.unsupported(" << psprecomp::hex32(pc + 4u) << "u, "
                         << psprecomp::hex32(slot.word)
                         << "u, \"control flow in delay slot\"); return;\n";
                    break;
                }

                if (is_branch(decoded.kind)) {
                    const std::uint32_t target = pc + 4u + static_cast<std::uint32_t>(
                        static_cast<std::int32_t>(decoded.immediate) * 4);
                    const std::uint32_t fallthrough = pc + 8u;
                    const bool likely_branch = is_likely_branch(decoded.kind);
                    const std::string condition = branch_condition(decoded);
                    if (is_link_branch(decoded.kind)) {
                        body << "    " << gpr_write(31u, mode) << psprecomp::hex32(pc + 8u) << "u);\n";
                    }
                    if (likely_branch) {
                        body << "    if (" << condition << ") {\n"
                             << emit_regular(slot, pc + 4u, mode);
                        if (g_record_transfers) body << "    rt.record_transfer(" << psprecomp::hex32(pc) << "u, " << psprecomp::hex32(decoded.word) << "u, " << psprecomp::hex32(target) << "u);\n";
                        emit_target(body, target, function.entry_labels, "        ", function.executable_base, function.unit_span_bytes, function.direct_entry_ids, function.import_stubs);
                        body << "    }\n";
                        if (g_record_transfers) body << "    rt.record_transfer(" << psprecomp::hex32(pc) << "u, " << psprecomp::hex32(decoded.word) << "u, " << psprecomp::hex32(fallthrough) << "u);\n";
                        emit_target(body, fallthrough, function.entry_labels, "    ", function.executable_base, function.unit_span_bytes, function.direct_entry_ids, function.import_stubs);
                    } else {
                        body << "    { const bool branch_taken = " << condition << ";\n"
                             << emit_regular(slot, pc + 4u, mode)
                             << "      if (branch_taken) {\n";
                        if (g_record_transfers) body << "    rt.record_transfer(" << psprecomp::hex32(pc) << "u, " << psprecomp::hex32(decoded.word) << "u, " << psprecomp::hex32(target) << "u);\n";
                        emit_target(body, target, function.entry_labels, "          ", function.executable_base, function.unit_span_bytes, function.direct_entry_ids, function.import_stubs);
                        body << "      }\n";
                        if (g_record_transfers) body << "    rt.record_transfer(" << psprecomp::hex32(pc) << "u, " << psprecomp::hex32(decoded.word) << "u, " << psprecomp::hex32(fallthrough) << "u);\n";
                        emit_target(body, fallthrough, function.entry_labels, "      ", function.executable_base, function.unit_span_bytes, function.direct_entry_ids, function.import_stubs);
                        body << "    }\n";
                    }
                } else if (decoded.kind == psprecomp::OpcodeKind::J ||
                           decoded.kind == psprecomp::OpcodeKind::Jal) {
                    const std::uint32_t target = ((pc + 4u) & 0xF0000000u) | (decoded.target << 2u);
                    if (decoded.kind == psprecomp::OpcodeKind::Jal) {
                        body << "    " << gpr_write(31u, mode) << psprecomp::hex32(pc + 8u) << "u);\n";
                    }
                    body << emit_regular(slot, pc + 4u, mode);
                    // P3P3DS frontier proof: record the edge actually executed,
                    // after its delay slot, even when the callee cannot chain.
                    if (g_record_transfers) body << "    rt.record_transfer(" << psprecomp::hex32(pc) << "u, "
                         << psprecomp::hex32(decoded.word) << "u, " << psprecomp::hex32(target) << "u);\n";
                    if (decoded.kind == psprecomp::OpcodeKind::J) {
                        emit_target(body, target, function.entry_labels, "    ", function.executable_base,
                                    function.unit_span_bytes, function.direct_entry_ids, function.import_stubs, true);
                    } else if (function.leaves != nullptr && function.leaves->contains(target)) {
                        // P3P3DS: a leaf (no calls, returns by `jr $ra`, never writes
                        // $ra) runs as a plain C++ call: no unit entry dispatch, no
                        // chained-call bookkeeping, no LOCAL_DISPATCH on return.
                        const std::uint32_t return_pc = pc + 8u;
                        const std::string call = "leaf_" + psprecomp::hex32(target).substr(2) + "(rt, ctx, aot_mem)";
                        if (function.entry_labels.contains(return_pc))
                            body << "    if (" << call << ") goto L_" << psprecomp::hex32(return_pc).substr(2) << ";\n"
                                 << "    return;\n";
                        else
                            body << "    if (" << call << ") ctx.pc = " << psprecomp::hex32(return_pc) << "u;\n"
                                 << "    return;\n";
                    } else if (function.entry_labels.contains(target) &&
                               !(function.import_stubs != nullptr &&
                                 function.import_stubs->contains(target))) { // P3P3DS: stubs first
                        // Fixed same-unit JAL: the destination is already a C++
                        // label. Going through ctx.pc + LOCAL_DISPATCH needlessly
                        // re-decodes a dense entry id and burns the local-transfer
                        // counter. The delay slot and $ra write have already run.
                        body << "    goto L_" << psprecomp::hex32(target).substr(2) << ";\n";
                    } else {
                        // Cross-unit call. PSP import stubs are deliberate outer-
                        // dispatcher boundaries; do not pay a guaranteed-failing
                        // generated-unit chain attempt before reaching them.
                        const std::uint32_t return_pc = pc + 8u;
                        const bool target_is_import = function.import_stubs != nullptr &&
                            function.import_stubs->contains(target);
                        if (target_is_import) {
                            body << "    ctx.pc = " << psprecomp::hex32(target) << "u;\n";
                            // P3P3DS: run the import in place and resume at the
                            // return address (Runtime::invoke_chained_import).
                            if (function.entry_labels.contains(return_pc))
                                body << "    if (rt.invoke_chained_import(ctx) && ctx.pc == "
                                     << psprecomp::hex32(return_pc) << "u) goto L_"
                                     << psprecomp::hex32(return_pc).substr(2) << ";\n";
                            body << "    return;\n";
                            // P3P3DS: was `continue`, which re-emitted this
                            // instruction forever (pc never advanced) in --auto.
                            break;
                        }
                        // Otherwise run the callee inline and resume locally only
                        // if it came back to our return address.
                        const bool direct_unit = function.unit_span_bytes != 0u &&
                            target >= function.executable_base &&
                            function.direct_entry_ids != nullptr &&
                            function.direct_entry_ids->contains(target); // P3P3DS: see emit_target
                        const std::uint32_t target_unit = direct_unit
                            ? (target - function.executable_base) / function.unit_span_bytes : 0u;
                        if (!direct_unit)
                            body << "    ctx.pc = " << psprecomp::hex32(target) << "u;\n";
                        if (function.entry_labels.contains(return_pc)) {
                            body << "    if (";
                            if (direct_unit)
                                body << direct_unit_chain_expression(target_unit, target, function.direct_entry_ids);
                            else
                                body << "rt.invoke_chained_call(ctx, &aot_mem_ref)";
                            body << " && ctx.pc == " << psprecomp::hex32(return_pc)
                                 << "u) goto L_" << psprecomp::hex32(return_pc).substr(2) << ";\n";
                        } else {
                            if (direct_unit)
                                body << "    (void)" << direct_unit_chain_expression(target_unit, target, function.direct_entry_ids) << ";\n";
                            else
                                body << "    (void)rt.invoke_chained_call(ctx, &aot_mem_ref);\n";
                        }
                        body << "    return;\n";
                    }
                } else {
                    const std::uint32_t link = decoded.rd == 0u ? 31u : decoded.rd;
                    body << "    jump_target = " << reg(decoded.rs) << ";\n";
                    if (decoded.kind == psprecomp::OpcodeKind::Jalr) {
                        body << "    " << gpr_write(link, mode) << psprecomp::hex32(pc + 8u) << "u);\n";
                    }
                    body << emit_regular(slot, pc + 4u, mode);
                    if (g_record_transfers) body << "    rt.record_transfer(" << psprecomp::hex32(pc) << "u, "
                         << psprecomp::hex32(decoded.word) << "u, jump_target);\n";
                    if (decoded.kind == psprecomp::OpcodeKind::Jalr) {
                        // Indirect call: same bounded chaining as a direct one.
                        // The runtime rejects import wrappers, so a JALR into
                        // the kernel still leaves through the dispatcher.
                        const std::uint32_t return_pc = pc + 8u;
                        body << "    ctx.pc = jump_target;\n";
                        if (function.entry_labels.contains(return_pc)) {
                            body << "    if (rt.invoke_chained_call(ctx, &aot_mem_ref) && ctx.pc == "
                                 << psprecomp::hex32(return_pc) << "u) goto L_"
                                 << psprecomp::hex32(return_pc).substr(2) << ";\n";
                        } else {
                            body << "    (void)rt.invoke_chained_call(ctx, &aot_mem_ref);\n";
                        }
                        body << "    return;\n";
                    } else {
                        // Plain JR, including `jr $ra`.  A return that lands in
                        // this unit continues locally; otherwise the chained
                        // caller one frame up recognizes its return address.
                        body << "    local_pc = jump_target;\n"
                             << "    if (++local_transfers < 2048u) { entry_id = 0u; goto LOCAL_DISPATCH; }\n"
                             << "    ctx.pc = jump_target;\n"
                             << "    return;\n";
                    }
                }
                break;
            }

            if (decoded.kind == psprecomp::OpcodeKind::Syscall ||
                decoded.kind == psprecomp::OpcodeKind::Vfpu ||
                decoded.kind == psprecomp::OpcodeKind::Unsupported) {
                body << "    rt.unsupported(" << psprecomp::hex32(pc) << "u, "
                     << psprecomp::hex32(decoded.word) << "u, \""
                     << cpp_escape(decoded.mnemonic) << " not lowered yet\"); return;\n";
                break;
            }

            const bool word_copy = decoded.kind == psprecomp::OpcodeKind::Lwl &&
                emit_aligned_word_copy_packet(body, memory, function.instructions, function.entry_labels, pc, mode);
            const auto packet = word_copy ? kWordCopyPacketBytes :
                emit_stack_packet(body, memory, function.instructions, function.entry_labels, pc, mode);
            if (!packet) body << emit_regular(decoded, pc, mode);
            const std::uint32_t next = pc + (packet ? packet : 4u);
            if (!function.instructions.contains(next)) {
                body << "    ctx.pc = " << psprecomp::hex32(next) << "u; return;\n";
                break;
            }
            if (function.entry_labels.contains(next)) {
                body << "    goto L_" << psprecomp::hex32(next).substr(2) << ";\n";
                break;
            }
            pc = next;
        }
    }
    body << "}\n\n";
    body << "void " << cpp_name << "(Runtime &rt, AllegrexContext &ctx) {\n"
         << "    auto aot_mem = rt.memory().aot_fast_view();\n"
         << "    " << cpp_name << "_entry(rt, ctx, 0u, aot_mem);\n}\n\n";
    return body.str();
}

// P3P3DS: leaf functions. A guest function qualifies when every path stays
// inside it and ends in `jr $ra`: no calls (JAL/JALR/linking branches), no
// syscalls or unlowered instructions, no other jumps out, no write to $ra, at
// most 200 instructions. Callers then run it as a plain C++ call (see the JAL
// case in emit_function_source): call overhead was a large share of the short
// VFPU math routines P3P's battles call thousands of times per frame
// (2026-11-28). A runtime override (Runtime::register_function) of a leaf's
// address is not seen by these direct calls; native overrides target
// non-leaf routines only.
// Second tier ("pure" functions): calls (JAL) and tail jumps (J) only to
// functions already in the direct set, built up by repeated passes, so
// recursion never qualifies and the C++ call depth stays bounded. These may
// save and restore $ra; their `jr $ra` checks it against the value on entry
// and otherwise hands the jump to the dispatcher (returns false).
bool emitted_code_is_plain(const std::string &text, bool ra_writes_allowed = false) {
    return (ra_writes_allowed ||
            (text.find("set_gpr(31,") == std::string::npos && text.find("gpr[31] =") == std::string::npos)) &&
           text.find("rt.unsupported") == std::string::npos && text.find("rt.stop") == std::string::npos &&
           text.find("return") == std::string::npos;
}

bool classify_leaf(const psprecomp::FunctionAnalysis &f, const psprecomp::GuestMemory &memory,
                   const std::set<std::uint32_t> &import_stubs,
                   const std::set<std::uint32_t> *callable = nullptr) {
    using K = psprecomp::OpcodeKind;
    const bool pure = callable != nullptr;
    if (f.truncated || f.unsupported_instruction_count != 0u || !f.indirect_call_sites.empty() ||
        f.labels.empty() || f.labels.size() > (pure ? 400u : 200u) || !f.labels.contains(f.entry))
        return false;
    if (!pure && !f.direct_calls.empty()) return false;
    if (pure) {
        if (f.direct_calls.empty() && !callable->contains(f.entry)) {} // a leaf found late is fine too
        for (const auto callee : f.direct_calls) {
            if (callee == f.entry) return false;
            if (import_stubs.contains(callee)) continue; // run inline when inline-safe, else unwinds
            if (!callable->contains(callee)) return false;
        }
    }
    bool returns = false;
    for (const auto pc : f.labels) {
        if (import_stubs.contains(pc)) return false;
        const auto d = psprecomp::decode_allegrex(memory.load32(pc));
        if (d.kind == K::Syscall || d.kind == K::Vfpu || d.kind == K::Unsupported) return false;
        if (!d.has_delay_slot()) {
            if (d.is_control_flow()) return false;
            if (!emitted_code_is_plain(emit_regular(d, pc), pure)) return false;
            if (!f.labels.contains(pc + 4u)) return false; // would fall out of the function
            continue;
        }
        const auto slot = psprecomp::decode_allegrex(memory.load32(pc + 4u));
        if (slot.is_control_flow() || slot.kind == K::Syscall || slot.kind == K::Vfpu ||
            slot.kind == K::Unsupported || !emitted_code_is_plain(emit_regular(slot, pc + 4u), pure))
            return false;
        if (is_branch(d.kind)) {
            if (is_link_branch(d.kind)) return false;
            const std::uint32_t target = pc + 4u + static_cast<std::uint32_t>(static_cast<std::int32_t>(d.immediate) * 4);
            if (!f.labels.contains(target) || !f.labels.contains(pc + 8u)) return false;
        } else if (d.kind == K::J) {
            const std::uint32_t target = ((pc + 4u) & 0xF0000000u) | (d.target << 2u);
            if (!f.labels.contains(target) &&
                !(pure && target != f.entry && callable->contains(target) && !import_stubs.contains(target)))
                return false;
        } else if (pure && d.kind == K::Jal) {
            const std::uint32_t target = ((pc + 4u) & 0xF0000000u) | (d.target << 2u);
            if (target == f.entry || !(callable->contains(target) || import_stubs.contains(target)) ||
                !f.labels.contains(pc + 8u))
                return false;
        } else if (d.kind == K::Jr && d.rs == 31u) {
            returns = true;
        } else {
            return false; // JAL, JALR, JR through another register
        }
    }
    return returns;
}

// #210: opt-in, forward-only integer leaves. A slot need not be a label.
// A conditional write (or a branch around a write) preserves the input value.
struct LeafRegisters {
    std::set<std::uint32_t> reads, writes;

    bool include(const psprecomp::DecodedInstruction &d, bool slot) {
        using K = psprecomp::OpcodeKind;
        if (slot && d.is_control_flow()) return false;
        switch (d.kind) {
        case K::Nop: return true;
        case K::Jr: return d.rs == 31u;
        case K::Beq: case K::Bne: case K::Beql: case K::Bnel:
            reads.insert(d.rt);
            [[fallthrough]];
        case K::Blez: case K::Bgtz: case K::Bltz: case K::Bgez:
        case K::Blezl: case K::Bgtzl: case K::Bltzl: case K::Bgezl:
            reads.insert(d.rs);
            return d.immediate > 0;
        case K::Lui:
            writes.insert(d.rt);
            break;
        case K::Addiu: case K::Slti: case K::Sltiu: case K::Andi: case K::Ori: case K::Xori:
            reads.insert(d.rs);
            writes.insert(d.rt);
            break;
        case K::Addu: case K::Subu: case K::And: case K::Or: case K::Xor: case K::Nor:
        case K::Slt: case K::Sltu: case K::Max: case K::Min: case K::Movz: case K::Movn:
        case K::Sllv: case K::Srlv: case K::Srav: case K::Rotrv:
            reads.insert(d.rs);
            [[fallthrough]];
        case K::Sll: case K::Srl: case K::Sra: case K::Rotr:
            reads.insert(d.rt);
            writes.insert(d.rd);
            break;
        default: return false; // Includes memory, traps, callbacks and non-GPR state.
        }
        return !writes.contains(31u);
    }

    bool collect(const psprecomp::FunctionAnalysis &f, const psprecomp::GuestMemory &memory) {
        if (f.labels.size() > 64u) return false;
        for (const auto pc : f.labels) {
            const auto d = psprecomp::decode_allegrex(memory.load32(pc));
            if (!include(d, false)) return false;
            if (d.has_delay_slot() && !include(psprecomp::decode_allegrex(memory.load32(pc + 4u)), true))
                return false;
        }
        writes.erase(0u);
        reads.erase(0u);
        return !writes.empty();
    }
};

// P3P3DS (#211): a direct function reads guest memory through its own copy of
// the view. Through the reference, every guest store could alias the view (and
// did for GCC), so the RAM pointer and limits were loaded again for each access.
// The view never changes after construction; callees still get the reference.
std::string use_local_memory_view(std::string text) {
    static const std::regex access(R"((rt\.memory\(\)|aot_mem)\.aot_(load|store)(8|16|32|q)\()");
    if (!std::regex_search(text, access)) return text;
    return "    const auto mem = aot_mem;\n" + std::regex_replace(text, access, "mem.aot_$2$3(");
}

// Direct functions return true when they returned to their caller's return
// address; false hands ctx.pc (already set) to the dispatcher: the caller
// unwinds (a pure function whose restored $ra differs from the one it got).
std::string emit_leaf_source(const psprecomp::FunctionAnalysis &f, const psprecomp::GuestMemory &memory,
                             bool pure = false, const std::set<std::uint32_t> *import_stubs = nullptr) {
    using K = psprecomp::OpcodeKind;
    if (const auto native = g_native_leaves.find(f.entry); native != g_native_leaves.end())
        return "bool leaf_" + psprecomp::hex32(f.entry).substr(2) +
               "(Runtime &rt, AllegrexContext &ctx, const GuestMemory::AotFastView &aot_mem) {\n    " +
               native->second.function + "(rt, ctx, aot_mem);\n    return true;\n}\n\n";
    LeafRegisters regs;
    const bool local = g_local_integer_leaves && !pure && !g_block_trace && regs.collect(f, memory);
    const auto mode = local ? GprMode::Local : GprMode::Direct;
    std::set<std::uint32_t> starts{f.entry};
    for (const auto pc : f.labels) {
        const auto d = psprecomp::decode_allegrex(memory.load32(pc));
        if (!d.has_delay_slot()) continue;
        if (is_branch(d.kind)) {
            starts.insert(pc + 4u + static_cast<std::uint32_t>(static_cast<std::int32_t>(d.immediate) * 4));
            starts.insert(pc + 8u);
        } else if (d.kind == K::J) {
            const std::uint32_t target = ((pc + 4u) & 0xF0000000u) | (d.target << 2u);
            if (f.labels.contains(target)) starts.insert(target);
        } else if (d.kind == K::Jal) {
            starts.insert(pc + 8u);
        }
    }
    const auto label = [](std::uint32_t a) { return "L_" + psprecomp::hex32(a).substr(2); };
    const auto direct = [](std::uint32_t a) { return "leaf_" + psprecomp::hex32(a).substr(2) + "(rt, ctx, aot_mem)"; };
    std::ostringstream body;
    const std::string signature = "bool leaf_" + psprecomp::hex32(f.entry).substr(2) +
        "(Runtime &rt, AllegrexContext &ctx, const GuestMemory::AotFastView &aot_mem) {\n"
        "    (void)rt; (void)aot_mem;\n";
    if (local) {
        // Initialize even write-only destinations for paths that skip the write.
        for (const auto r : regs.reads)
            if (!regs.writes.contains(r))
                body << "    const std::uint32_t " << local_gpr(r) << " = " << reg(r) << ";\n";
        for (const auto r : regs.writes)
            body << "    std::uint32_t " << local_gpr(r) << " = " << reg(r) << ";\n";
    }
    if (pure) body << "    const std::uint32_t entry_ra = ctx.gpr[31];\n";
    body << "    goto " << label(f.entry) << ";\n";
    for (const auto start : starts) {
        body << label(start) << ":\n";
        if (g_block_trace) body << "    psp_host_block = " << psprecomp::hex32(start) << "u;\n";
        if (f.labels.contains(start) && starts.contains(start + 24u) && f.labels.contains(start + 24u))
            emit_forward_byte_copy(body, memory, f.labels, start);
        if (f.labels.contains(start))
            emit_word_copy_loop(body, memory, f.labels, start);
        for (std::uint32_t pc = start; f.labels.contains(pc);) {
            if (pc != start && starts.contains(pc)) { body << "    goto " << label(pc) << ";\n"; break; }
            const auto d = psprecomp::decode_allegrex(memory.load32(pc));
            if (!d.has_delay_slot()) {
                const bool word_copy = d.kind == K::Lwl && emit_aligned_word_copy_packet(body, memory, f.labels, starts, pc);
                const auto packet = word_copy ? kWordCopyPacketBytes :
                    emit_stack_packet(body, memory, f.labels, starts, pc);
                if (!packet) body << emit_regular(d, pc, mode);
                pc += packet ? packet : 4u;
                if (starts.contains(pc)) { body << "    goto " << label(pc) << ";\n"; break; }
                continue;
            }
            const auto slot = psprecomp::decode_allegrex(memory.load32(pc + 4u));
            if (is_branch(d.kind)) {
                const std::uint32_t target = pc + 4u + static_cast<std::uint32_t>(static_cast<std::int32_t>(d.immediate) * 4);
                const std::string condition = branch_condition(d, mode);
                if (is_likely_branch(d.kind)) {
                    body << "    if (" << condition << ") {\n" << emit_regular(slot, pc + 4u, mode)
                         << "        goto " << label(target) << ";\n    }\n"
                         << "    goto " << label(pc + 8u) << ";\n";
                } else {
                    body << "    { const bool branch_taken = " << condition << ";\n" << emit_regular(slot, pc + 4u, mode)
                         << "      if (branch_taken) goto " << label(target) << ";\n"
                         << "      goto " << label(pc + 8u) << ";\n    }\n";
                }
            } else if (d.kind == K::J) {
                const std::uint32_t target = ((pc + 4u) & 0xF0000000u) | (d.target << 2u);
                body << emit_regular(slot, pc + 4u, mode);
                if (f.labels.contains(target)) body << "    goto " << label(target) << ";\n";
                else body << "    return " << direct(target) << "; // tail call\n";
            } else if (d.kind == K::Jal) {
                const std::uint32_t target = ((pc + 4u) & 0xF0000000u) | (d.target << 2u);
                body << "    " << gpr_write(31u, GprMode::Direct) << psprecomp::hex32(pc + 8u) << "u);\n" << emit_regular(slot, pc + 4u, mode);
                if (import_stubs != nullptr && import_stubs->contains(target)) {
                    // P3P3DS: run the import in place (Runtime::invoke_chained_import)
                    // and resume locally if it returned to pc + 8 on the same thread.
                    body << "    ctx.pc = " << psprecomp::hex32(target) << "u;\n"
                         << "    if (!rt.invoke_chained_import(ctx) || ctx.pc != "
                         << psprecomp::hex32(pc + 8u) << "u) return false;\n";
                } else {
                    body << "    if (!" << direct(target) << ") return false;\n";
                }
                body << "    goto " << label(pc + 8u) << ";\n";
            } else if (pure) { // jr $ra
                body << "    { const std::uint32_t jump_target = ctx.gpr[31];\n" << emit_regular(slot, pc + 4u, mode)
                     << "      if (jump_target != entry_ra) { ctx.pc = jump_target; return false; }\n"
                     << "      return true; }\n";
            } else { // jr $ra of a leaf (never writes $ra): back at the caller's return address
                body << emit_regular(slot, pc + 4u, mode);
                if (local)
                    for (const auto r : regs.writes)
                        body << "    " << reg(r) << " = " << local_gpr(r) << ";\n";
                body << "    return true;\n";
            }
            break;
        }
    }
    return signature + use_local_memory_view(body.str()) + "}\n\n";
}

void write_import_wrappers(std::ostream &out, const std::vector<psprecomp::PspImport> &imports) {
    for (std::size_t i = 0; i < imports.size(); ++i) {
        out << "static void import_" << i << "(Runtime &rt, AllegrexContext &ctx) {\n"
            << "    const RuntimeExecutionContextToken caller_context = capture_runtime_execution_context();\n"
            << "    const std::uint32_t import_pc = ctx.pc;\n"
            << "    const std::uint32_t return_address = ctx.gpr[31];\n"
            << "    rt.invoke_import_cached(" << i << "u, \"" << cpp_escape(imports[i].library) << "\", "
            << psprecomp::hex32(imports[i].nid) << "u, ctx);\n"
            << "    if (!rt.stopped() && runtime_execution_context_matches(caller_context) &&\n"
            << "        ctx.pc == import_pc) ctx.pc = return_address;\n"
            << "}\n\n";
    }
}

struct ImagePatch { std::uint32_t address{}, value{}, width{}; }; // P3P3DS: see load_patches; complete for the vector below
void write_patch_function(std::ostream &out, const std::vector<ImagePatch> &patches); // P3P3DS

int generate_manual(const std::filesystem::path &elf_path,
                    const std::filesystem::path &csv_path,
                    const std::filesystem::path &output_path) {
    const auto elf = psprecomp::Elf32Image::from_file(elf_path);
    auto functions = load_functions(csv_path);
    const std::uint32_t load_base = psprecomp::kDefaultPspUserLoadBase;
    if (elf.is_psp_prx()) {
        for (auto &function : functions) if (function.address < load_base) function.address += load_base;
    }

    psprecomp::GuestMemory memory;
    (void)elf.load_and_relocate(memory, load_base);
    std::vector<psprecomp::PspImport> imports;
    if (const auto module = elf.find_module_info(memory, load_base)) imports = elf.scan_imports(memory, *module);

    const auto ranges = psprecomp::executable_ranges(elf, load_base);
    std::map<std::uint32_t, std::string> known_seeds;
    for (const auto &fn : functions) {
        known_seeds.emplace(fn.address, fn.name);
    }

    std::ofstream out(output_path);
    if (!out) throw psprecomp::Error("Cannot create generated source");
    out << "#include \"psprecomp/runtime.hpp\"\n#include <bit>\n#include <cmath>\n#include <cstdint>\n#include <limits>\n\nnamespace psprecomp {\n";

    struct MergedFunction {
        std::string name;
        std::uint32_t primary_address{};
        std::set<std::uint32_t> instructions;
        std::set<std::uint32_t> entry_labels;
    };
    std::vector<MergedFunction> merged_functions;
    std::map<std::string, std::size_t> name_to_index;

    for (const auto &function : functions) {
        std::size_t idx = 0;
        const auto it = name_to_index.find(function.name);
        if (it == name_to_index.end()) {
            idx = merged_functions.size();
            name_to_index[function.name] = idx;
            merged_functions.push_back({function.name, function.address, {}, {}});
        } else {
            idx = it->second;
        }
        auto &target = merged_functions[idx];

        if (function.is_cfg) {
            const auto fa = psprecomp::analyze_function(function.address, memory, ranges, known_seeds);
            for (const auto pc : fa.labels) target.instructions.insert(pc);
            for (const auto pc : fa.entry_labels) target.entry_labels.insert(pc);
        } else {
            const std::uint32_t end = function.address + function.size;
            for (std::uint32_t pc = function.address; pc < end;) {
                target.instructions.insert(pc);
                target.entry_labels.insert(pc);
                const auto decoded = psprecomp::decode_allegrex(memory.load32(pc));
                pc += decoded.has_delay_slot() ? 8u : 4u;
            }
        }
    }

    std::set<std::uint32_t> manual_import_stubs;
    for (const auto &import : imports) manual_import_stubs.insert(import.stub_address);
    std::vector<GeneratedFunctionInput> generated;
    for (const auto &fn : merged_functions) {
        GeneratedFunctionInput input{fn.name, fn.primary_address, fn.instructions, fn.entry_labels};
        input.import_stubs = &manual_import_stubs; // P3P3DS: see emit_target
        out << emit_function_source(input, memory, safe_name(input.name, input.address), GprMode::Checked);
        generated.push_back(std::move(input));
    }

    write_import_wrappers(out, imports);
    write_patch_function(out, {}); // P3P3DS: manual mode applies no patches
    out << "void register_generated_functions(Runtime &runtime) {\n";
    for (const auto &function : generated) {
        const auto cpp_name = safe_name(function.name, function.address);
        for (const auto label : function.entry_labels) {
            out << "    runtime.register_function(" << psprecomp::hex32(label) << "u, &"
                << cpp_name << ", \"" << cpp_escape(function.name) << "\");\n";
        }
    }
    for (std::size_t i = 0; i < imports.size(); ++i) {
        out << "    runtime.register_function(" << psprecomp::hex32(imports[i].stub_address)
            << "u, &import_" << i << ", \"" << cpp_escape(imports[i].library)
            << "::" << psprecomp::hex32(imports[i].nid) << "\");\n";
    }
    out << "}\n} // namespace psprecomp\n";
    std::cout << "Generated " << generated.size() << " manual functions, " << imports.size()
              << " import wrappers into " << output_path.string() << "\n";
    return 0;
}


std::string lower_aot_memory_accesses(std::string text) {
    // the outer generated-unit wrapper creates one AotFastView and
    // compile-time direct chains pass it by reference across unit boundaries.
    // Lower ordinary aligned byte/half/word accesses to that shared view.
    static const std::regex access_pattern(
        R"(rt\.memory\(\)\.aot_(load|store)(8|16|32|q)\()" ); // P3P3DS: q = lv.q / sv.q
    return std::regex_replace(text, access_pattern, "aot_mem.aot_$1$2(");
}

std::string lower_constant_fpr_accesses(std::string text) {
    // All Allegrex FPR operands emitted by the decoder are architectural
    // constants in [0,31]. Avoid helper calls/bounds branches in enormous AOT
    // functions so MSVC can keep float lanes in registers across basic blocks.
    const std::regex read_pattern(R"(ctx\.fpr_bits\(([0-9]+)\))");
    std::smatch match;
    std::string lowered;
    lowered.reserve(text.size());
    std::string::const_iterator begin = text.cbegin();
    while (std::regex_search(begin, text.cend(), match, read_pattern)) {
        lowered.append(begin, match[0].first);
        const auto index = static_cast<std::uint32_t>(std::strtoul(match[1].str().c_str(), nullptr, 10));
        if (index < 32u)
            lowered += "std::bit_cast<std::uint32_t>(ctx.fpr[" + std::to_string(index) + "])";
        else
            lowered.append(match[0].first, match[0].second);
        begin = match[0].second;
    }
    lowered.append(begin, text.cend());
    text = std::move(lowered);

    constexpr std::string_view needle = "ctx.set_fpr_bits(";
    // P3P3DS: linear rebuild instead of O(n^2) in-place replace (see above).
    lowered.clear();
    lowered.reserve(text.size());
    std::size_t copied = 0u;
    std::size_t search = 0u;
    while ((search = text.find(needle, search)) != std::string::npos) {
        std::size_t cursor = search + needle.size();
        while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor]))) ++cursor;
        const std::size_t index_begin = cursor;
        while (cursor < text.size() && std::isdigit(static_cast<unsigned char>(text[cursor]))) ++cursor;
        if (cursor == index_begin) { search += needle.size(); continue; }
        const auto index = static_cast<std::uint32_t>(
            std::strtoul(text.substr(index_begin, cursor - index_begin).c_str(), nullptr, 10));
        while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor]))) ++cursor;
        if (index >= 32u || cursor >= text.size() || text[cursor] != ',') {
            search += needle.size(); continue;
        }
        const std::size_t expression_begin = cursor + 1u;
        int depth = 1;
        bool in_string = false, in_char = false, escaped = false;
        std::size_t close = std::string::npos;
        for (cursor = expression_begin; cursor < text.size(); ++cursor) {
            const char ch = text[cursor];
            if (escaped) { escaped = false; continue; }
            if ((in_string || in_char) && ch == '\\') { escaped = true; continue; }
            if (!in_char && ch == '"') { in_string = !in_string; continue; }
            if (!in_string && ch == '\'') { in_char = !in_char; continue; }
            if (in_string || in_char) continue;
            if (ch == '(') ++depth;
            else if (ch == ')' && --depth == 0) { close = cursor; break; }
        }
        if (close == std::string::npos) { search += needle.size(); continue; }
        std::size_t first = expression_begin, last = close;
        while (first < last && std::isspace(static_cast<unsigned char>(text[first]))) ++first;
        while (last > first && std::isspace(static_cast<unsigned char>(text[last - 1u]))) --last;
        const std::string expression = text.substr(first, last - first);
        const std::string replacement = "ctx.fpr[" + std::to_string(index) +
            "] = std::bit_cast<float>(" + expression + ")";
        lowered.append(text, copied, search - copied);
        lowered += replacement;
        search = close + 1u;
        copied = search;
    }
    lowered.append(text, copied, std::string::npos);
    return lowered;
}

// P3P3DS: find the literal helper name first so each regex only examines candidate
// calls instead of searching the full generated unit at every position.
std::string replace_vfpu_calls(std::string text, std::string_view prefix,
                               const std::regex &pattern, std::string_view replacement) {
    std::string result;
    std::smatch match;
    std::size_t copied = 0;
    std::size_t search = 0;
    while ((search = text.find(prefix, search)) != std::string::npos) {
        if (!std::regex_search(text.cbegin() + search, text.cend(), match, pattern,
                               std::regex_constants::match_continuous)) {
            search += prefix.size();
            continue;
        }
        if (copied == 0) result.reserve(text.size());
        result.append(text, copied, search - copied);
        match.format(std::back_inserter(result), replacement.data(),
                     replacement.data() + replacement.size());
        search += match.length();
        copied = search;
    }
    if (copied == 0) return text;
    result.append(text, copied, std::string::npos);
    return result;
}

// VFPU operands in automatic AOT are encoded literals. Convert the
// generic lane/prefix helpers into compile-time templates so row/column mapping,
// scalar-vs-control selection and 1..4-lane loops disappear before MSVC sees the
// giant translation units. Dynamic-size matrix helpers remain untouched.
std::string lower_constant_vfpu_accesses(std::string text) {
    const std::regex read_prefix(
        R"(ctx\.read_vfpu_vector_with_source_prefix\(([A-Za-z0-9_]+), ([0-9]+)u, ([1-4])u, ([01])u\);)" );
    text = replace_vfpu_calls(std::move(text), "ctx.read_vfpu_vector_with_source_prefix(",
        read_prefix, "ctx.read_vfpu_vector_with_source_prefix_ct<$2u, $3u, $4u>($1);");

    const std::regex read_plain(
        R"(ctx\.read_vfpu_vector\(([A-Za-z0-9_]+), ([0-9]+)u, ([1-4])u\);)" );
    text = replace_vfpu_calls(std::move(text), "ctx.read_vfpu_vector(",
        read_plain, "ctx.read_vfpu_vector_ct<$2u, $3u>($1);");

    const std::regex write_prefix(
        R"(ctx\.write_vfpu_vector_with_destination_prefix\(([A-Za-z0-9_]+), ([0-9]+)u, ([1-4])u\);)" );
    text = replace_vfpu_calls(std::move(text), "ctx.write_vfpu_vector_with_destination_prefix(",
        write_prefix, "ctx.write_vfpu_vector_with_destination_prefix_ct<$2u, $3u>($1);");

    const std::regex write_plain(
        R"(ctx\.write_vfpu_vector\(([A-Za-z0-9_]+), ([0-9]+)u, ([1-4])u\);)" );
    text = replace_vfpu_calls(std::move(text), "ctx.write_vfpu_vector(",
        write_plain, "ctx.write_vfpu_vector_ct<$2u, $3u>($1);");

    const std::regex source_prefix_plain(
        R"(ctx\.apply_vfpu_source_prefix\(([A-Za-z0-9_]+), ([1-4])u, ([01])u\);)" );
    text = replace_vfpu_calls(std::move(text), "ctx.apply_vfpu_source_prefix(",
        source_prefix_plain, "ctx.apply_vfpu_source_prefix_ct<$2u, $3u>($1);");

    const std::regex fpu_to_word(
        R"(ctx\.fpu_float_to_word\(([^,\n]+), ([0-3])u\))" );
    text = replace_vfpu_calls(std::move(text), "ctx.fpu_float_to_word(",
        fpu_to_word, "ctx.fpu_float_to_word_ct<$2u>($1)");

    const std::regex vcmp(
        R"(ctx\.execute_vfpu_vcmp\(([0-9]+)u, ([0-9]+)u, ([1-4])u, ([0-9]+)u\);)" );
    text = replace_vfpu_calls(std::move(text), "ctx.execute_vfpu_vcmp(",
        vcmp, "ctx.execute_vfpu_vcmp_ct<$1u, $2u, $3u, $4u>();");

    const std::regex vcmov(
        R"(ctx\.execute_vfpu_vcmov\(([0-9]+)u, ([0-9]+)u, ([1-4])u, ([0-7])u, (true|false)\);)" );
    text = replace_vfpu_calls(std::move(text), "ctx.execute_vfpu_vcmov(",
        vcmov, "ctx.execute_vfpu_vcmov_ct<$1u, $2u, $3u, $4u, $5>();");

    const std::regex vdot(
        R"(ctx\.execute_vfpu_vdot\(([0-9]+)u, ([0-9]+)u, ([0-9]+)u, ([1-4])u\);)" );
    text = replace_vfpu_calls(std::move(text), "ctx.execute_vfpu_vdot(",
        vdot, "ctx.execute_vfpu_vdot_ct<$1u, $2u, $3u, $4u>();");

    const std::regex vscl(
        R"(ctx\.execute_vfpu_vscl\(([0-9]+)u, ([0-9]+)u, ([0-9]+)u, ([1-4])u\);)" );
    text = replace_vfpu_calls(std::move(text), "ctx.execute_vfpu_vscl(",
        vscl, "ctx.execute_vfpu_vscl_ct<$1u, $2u, $3u, $4u>();");

    // P3P3DS: matrix helpers with literal registers and sides.
    const std::regex matrix_read(
        R"(ctx\.read_vfpu_matrix\(([A-Za-z0-9_]+), ([0-9]+)u, ([1-4])u\);)" );
    text = replace_vfpu_calls(std::move(text), "ctx.read_vfpu_matrix(",
        matrix_read, "ctx.read_vfpu_matrix_ct<$2u, $3u>($1);");
    const std::regex matrix_write(
        R"(ctx\.write_vfpu_matrix\(([A-Za-z0-9_]+), ([0-9]+)u, ([1-4])u\);)" );
    text = replace_vfpu_calls(std::move(text), "ctx.write_vfpu_matrix(",
        matrix_write, "ctx.write_vfpu_matrix_ct<$2u, $3u>($1);");
    const std::regex matrix_init(
        R"(ctx\.execute_vfpu_matrix_init\(([0-9]+)u, ([1-4])u, ([367])u\);)" );
    text = replace_vfpu_calls(std::move(text), "ctx.execute_vfpu_matrix_init(",
        matrix_init, "ctx.execute_vfpu_matrix_init_ct<$1u, $2u, $3u>();");
    const std::regex vmmov(
        R"(ctx\.execute_vfpu_vmmov\(([0-9]+)u, ([0-9]+)u, ([1-4])u\);)" );
    text = replace_vfpu_calls(std::move(text), "ctx.execute_vfpu_vmmov(",
        vmmov, "ctx.execute_vfpu_vmmov_ct<$1u, $2u, $3u>();");
    const std::regex vmscl(
        R"(ctx\.execute_vfpu_vmscl\(([0-9]+)u, ([0-9]+)u, ([0-9]+)u, ([1-4])u\);)" );
    text = replace_vfpu_calls(std::move(text), "ctx.execute_vfpu_vmscl(",
        vmscl, "ctx.execute_vfpu_vmscl_ct<$1u, $2u, $3u, $4u>();");

    const std::regex scalar_read(R"(ctx\.vfpu_scalar_bits\(([0-9]+)u\))");
    text = replace_vfpu_calls(std::move(text), "ctx.vfpu_scalar_bits(",
        scalar_read, "ctx.vfpu_scalar_bits_ct<$1u>()");

    // set_vfpu_scalar_bits second arguments in generated code stay on one line.
    const std::regex scalar_write(
        R"(ctx\.set_vfpu_scalar_bits\(([0-9]+)u, ([^;\n]+)\);)" );
    text = replace_vfpu_calls(std::move(text), "ctx.set_vfpu_scalar_bits(",
        scalar_write, "ctx.set_vfpu_scalar_bits_ct<$1u>($2);");
    return text;
}

bool write_text_if_changed(const std::filesystem::path &path, const std::string &text) {
    if (std::ifstream existing(path, std::ios::binary); existing) {
        const std::string old((std::istreambuf_iterator<char>(existing)), std::istreambuf_iterator<char>());
        if (old == text) return false;
    }
    const auto temporary = path.string() + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) throw psprecomp::Error("Cannot create generated file: " + path.string());
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
    }
    std::filesystem::rename(temporary, path);
    return true;
}

// P3P3DS: optional patch list ("<address> <value> <width>" hex lines),
// applied after relocation so generated code and
// the runtime image (apply_generated_patches) both see the patched EBOOT.
std::vector<ImagePatch> load_patches(const std::filesystem::path &path) {
    std::vector<ImagePatch> patches;
    if (path.empty()) return patches;
    std::ifstream in(path);
    if (!in) throw psprecomp::Error("Cannot open patch list: " + path.string());
    std::string a, v, w;
    while (in >> a >> v >> w) {
        const ImagePatch p{parse_hex(a), parse_hex(v), static_cast<std::uint32_t>(std::stoul(w))};
        if (p.width != 1u && p.width != 2u && p.width != 4u) throw psprecomp::Error("Invalid patch width");
        patches.push_back(p);
    }
    return patches;
}
void apply_patches(psprecomp::GuestMemory &memory, const std::vector<ImagePatch> &patches) {
    for (const auto &p : patches) {
        if (p.width == 4u) memory.store32(p.address, p.value);
        else if (p.width == 2u) memory.store16(p.address, static_cast<std::uint16_t>(p.value));
        else memory.store8(p.address, static_cast<std::uint8_t>(p.value));
    }
}
void write_patch_function(std::ostream &out, const std::vector<ImagePatch> &patches) {
    out << "void apply_generated_patches(GuestMemory &memory) {\n";
    if (patches.empty()) out << "    (void)memory;\n";
    for (const auto &p : patches) {
        const char *store = p.width == 4u ? "store32" : p.width == 2u ? "store16" : "store8";
        out << "    memory." << store << "(" << psprecomp::hex32(p.address) << "u, " << psprecomp::hex32(p.value) << "u);\n";
    }
    out << "}\n";
}

int generate_auto(const std::filesystem::path &elf_path,
                  const std::filesystem::path &output_dir,
                  std::uint32_t load_base,
                  std::uint32_t unit_span_bytes,
                  const std::filesystem::path &patch_path = {}) {
    const auto elf = psprecomp::Elf32Image::from_file(elf_path);
    psprecomp::GuestMemory memory;
    (void)elf.load_and_relocate(memory, load_base);
    const auto patches = load_patches(patch_path);
    apply_patches(memory, patches);
    std::vector<psprecomp::PspImport> imports;
    if (const auto module = elf.find_module_info(memory, load_base)) imports = elf.scan_imports(memory, *module);
    std::set<std::uint32_t> import_stubs;
    for (const auto &import : imports) import_stubs.insert(import.stub_address);
    auto program = psprecomp::analyze_program(elf, memory, load_base, 131072u, g_extra_entries);
    // P3P3DS: never emit the 8-byte import stubs (`jr ra` + delay slot) as
    // ordinary code. Their PCs belong to the import wrappers; a local JR or
    // dispatch-table entry into the stub body would silently skip the HLE.
    for (const auto stub : import_stubs) {
        for (std::uint32_t pc = stub; pc < stub + 8u; pc += 4u) {
            program.covered_labels.erase(pc);
            program.covered_entry_labels.erase(pc);
        }
    }
    if (program.executable_ranges.empty()) throw psprecomp::Error("ELF has no executable ranges");

    // P3P3DS: leaf functions run as plain C++ calls (classify_leaf).
    std::set<std::uint32_t> leaves;
    std::map<std::uint32_t, const psprecomp::FunctionAnalysis *> leaf_functions;
    std::set<std::uint32_t> pure_functions; // direct functions that call others (tier >= 1)
    for (const auto &f : program.functions) {
        if (leaves.contains(f.entry) || !program.covered_labels.contains(f.entry)) continue;
        if (!classify_leaf(f, memory, import_stubs)) continue;
        leaves.insert(f.entry);
        leaf_functions[f.entry] = &f;
    }
    const std::size_t strict_leaves = leaves.size();
    for (int tier = 1; tier <= 6; ++tier) { // callers of direct functions, bounded depth
        std::vector<const psprecomp::FunctionAnalysis *> found;
        for (const auto &f : program.functions) {
            if (leaves.contains(f.entry) || !program.covered_labels.contains(f.entry)) continue;
            if (classify_leaf(f, memory, import_stubs, &leaves)) found.push_back(&f);
        }
        if (found.empty()) break;
        for (const auto *f : found) {
            leaves.insert(f->entry);
            leaf_functions[f->entry] = f;
            pure_functions.insert(f->entry);
        }
    }

    for (const auto &[address, native] : g_native_leaves) { // P3P3DS
        std::uint32_t h = 0x811C9DC5u;
        for (std::uint32_t a = address; a < address + native.size; a += 4u) {
            const std::uint32_t w = memory.load32(a);
            for (int k = 0; k < 4; ++k) h = (h ^ ((w >> (8 * k)) & 0xFFu)) * 0x01000193u;
        }
        if (h != native.hash)
            throw psprecomp::Error("Native leaf " + psprecomp::hex32(address) + " code hash is " + psprecomp::hex32(h));
        if (!leaves.contains(address) || pure_functions.contains(address))
            throw psprecomp::Error("Native leaf " + psprecomp::hex32(address) + " is not a strict leaf function");
    }
    // P3P3DS (#167): direct functions and native leaves record no control
    // transfers. A build that records them (diagnostics, the default) keeps
    // every function behind the dispatcher with its instruction-exact
    // translation, as native blocks and stack ranges below already do; only
    // --no-transfer-records builds (3DS, PC production) call them directly.
    // The checks above still run, so a wrong native leaf list fails here too.
    const std::size_t classified_direct = leaves.size();
    if (g_record_transfers) {
        leaves.clear();
        leaf_functions.clear();
        pure_functions.clear();
    }

    const auto matches_code = [&](std::uint32_t address, std::uint32_t size, std::uint32_t expected) {
        if (!size || !memory.contains(address, size)) return false;
        std::uint32_t hash = 0x811C9DC5u;
        for (std::uint32_t i = 0; i < size; ++i) hash = (hash ^ memory.load8(address + i)) * 0x01000193u;
        return hash == expected;
    };
    std::erase_if(g_native_blocks, [&](const auto &entry) {
        const auto &[pc, block] = entry;
        return !matches_code(pc, block.loop.size, block.loop.hash) ||
               !matches_code(block.helper, block.helper_size, block.helper_hash);
    });

    std::filesystem::create_directories(output_dir);
    const std::uint32_t executable_base = program.executable_ranges.front().start;

    // Emit every discovered guest instruction once. Function seeds remain analysis
    // metadata and dispatcher entries, but overlapping CFGs no longer duplicate C++.
    std::set<std::uint32_t> global_entries = program.covered_entry_labels;
    for (const auto &[seed, source] : program.seeds) {
        (void)source;
        if (program.covered_labels.contains(seed)) global_entries.insert(seed);
    }
    for (const auto pc : program.covered_labels) {
        const std::uint32_t bucket_start = executable_base + ((pc - executable_base) / unit_span_bytes) * unit_span_bytes;
        if (pc == bucket_start || !program.covered_labels.contains(pc - 4u)) global_entries.insert(pc);
    }

    struct Unit {
        std::uint32_t bucket{};
        std::set<std::uint32_t> instructions;
        std::set<std::uint32_t> entries;
    };
    std::map<std::uint32_t, Unit> units_by_bucket;
    for (const auto pc : program.covered_labels) {
        const std::uint32_t bucket = (pc - executable_base) / unit_span_bytes;
        auto &unit = units_by_bucket[bucket];
        unit.bucket = bucket;
        unit.instructions.insert(pc);
    }
    for (const auto entry : global_entries) {
        const std::uint32_t bucket = (entry - executable_base) / unit_span_bytes;
        auto it = units_by_bucket.find(bucket);
        if (it != units_by_bucket.end() && it->second.instructions.contains(entry)) it->second.entries.insert(entry);
    }

    std::vector<Unit> units;
    units.reserve(units_by_bucket.size());
    for (auto &[bucket, unit] : units_by_bucket) {
        (void)bucket;
        if (!unit.entries.empty()) units.push_back(std::move(unit));
    }

    // assign the same compact entry ids used by each unit's dense
    // dispatcher globally before emission. Fixed cross-unit edges can pass the
    // destination id directly and skip the target unit's PC->entry table lookup.
    std::map<std::uint32_t, std::uint16_t> direct_entry_ids;
    for (const auto &unit : units) {
        std::uint16_t id = 1u;
        for (const auto label : unit.entries) direct_entry_ids[label] = id++;
    }

    // External declarations let fixed cross-unit edges become native direct
    // calls. Under MSVC /GL + /LTCG the linker can optimize across these TUs
    // instead of forcing every known edge through a function-pointer branch.
    const auto units_header_path = output_dir / "generated_units.hpp";
    std::ostringstream units_header;
    units_header << "#pragma once\n\n#include <cstdint>\n#include \"psprecomp/guest_memory.hpp\"\n\nnamespace psprecomp {\nclass Runtime;\nstruct AllegrexContext;\n";
    for (const auto &unit : units) {
        units_header << "void " << generated_unit_cpp_name(unit.bucket)
                     << "(Runtime &, AllegrexContext &);\n";
        units_header << "void " << generated_unit_cpp_entry_name(unit.bucket)
                     << "(Runtime &, AllegrexContext &, std::uint16_t, GuestMemory::AotFastView &);\n";
    }
    for (const auto leaf : leaves)
        units_header << "bool leaf_" << psprecomp::hex32(leaf).substr(2)
                     << "(Runtime &, AllegrexContext &, const GuestMemory::AotFastView &);\n";
    units_header << "} // namespace psprecomp\n";
    (void)write_text_if_changed(units_header_path, units_header.str());

    std::set<std::filesystem::path> expected_cpp;
    std::size_t rewritten_units = 0u;
    std::size_t registered_entries = 0u;
    for (const auto &unit : units) {
        std::ostringstream suffix;
        suffix << std::setfill('0') << std::setw(4) << unit.bucket;
        const std::string suffix_text = suffix.str();
        const auto path = output_dir / ("generated_unit_" + suffix_text + ".cpp");
        expected_cpp.insert(path.filename());

        const GeneratedFunctionInput generated_unit{
            "recomp_unit_" + suffix_text,
            executable_base + unit.bucket * unit_span_bytes,
            unit.instructions,
            unit.entries,
            executable_base,
            unit_span_bytes,
            &direct_entry_ids,
            &import_stubs,
            &leaves,
        };
        std::string leaf_text;
        for (auto it = leaf_functions.lower_bound(generated_unit.address);
             it != leaf_functions.end() && it->first < generated_unit.address + unit_span_bytes; ++it)
            leaf_text += emit_leaf_source(*it->second, memory, pure_functions.contains(it->first), &import_stubs);

        std::ostringstream out;
        out << "#include \"psprecomp/runtime.hpp\"\n#include \"generated_units.hpp\"\n#include <bit>\n#include <cmath>\n#include <cstdint>\n#include <limits>\n";
        {   // P3P3DS: headers of the native leaves emitted into this unit
            std::set<std::string> headers;
            for (const auto &[address, native] : g_native_leaves)
                if (address >= generated_unit.address && address < generated_unit.address + unit_span_bytes)
                    headers.insert(native.header);
            for (const auto &[pc, block] : g_native_blocks)
                if (unit.entries.contains(pc)) headers.insert(block.loop.header);
            for (const auto &h : headers) out << "#include \"" << h << "\"\n";
        }
        if (g_block_trace) out << "extern \"C\" { extern volatile std::uint32_t psp_host_block; }\n";
        out << "\nnamespace psprecomp {\n";
        // The register-cache lowering passes (per-basic-block GPR/FPR caches and
        // the cross-unit hot-register cache) are deliberately absent.  They kept
        // large numbers of guest registers live in C++ locals and in a second
        // long-lived object alongside AllegrexContext; inside the ~10,000-line
        // single functions emitted here, that drove MSVC's optimizer past the
        // point where it converges.  Affected units never finished compiling and
        // each grew past 2 GB, exhausting system memory during a normal build.
        // This pipeline matches the last configuration observed booting on
        // hardware.
        out << lower_constant_vfpu_accesses(
                lower_aot_memory_accesses(
                    lower_constant_fpr_accesses(
                        emit_function_source(generated_unit, memory, generated_unit.name, GprMode::Direct) + leaf_text)));
        out << "void register_generated_unit_" << unit.bucket << "(Runtime &runtime) {\n";
        out << "    runtime.register_generated_unit(" << unit.bucket << "u, "
            << psprecomp::hex32(generated_unit.address) << "u, " << unit_span_bytes
            << "u, &" << generated_unit.name << ", &"
            << generated_unit_cpp_entry_name(unit.bucket) << ");\n";
        registered_entries += unit.entries.size();
        if (uses_dense_dispatch(unit.entries)) {
            // P3P3DS: a loop over the entry table. One call per entry made this
            // run-once code 27 % of the 3DS .text (170,815 calls).
            const auto first = *unit.entries.begin();
            out << "    for (std::uint32_t i = 0u; i < " << ((*unit.entries.rbegin() - first) / 4u + 1u) << "u; ++i)\n"
                << "        if (kEntryIds_" << generated_unit.name << "[i] != 0u) runtime.register_function("
                << psprecomp::hex32(first) << "u + i * 4u, &"
                << generated_unit.name << ", \"" << generated_unit.name << "\");\n";
        } else {
            for (const auto label : unit.entries) {
                out << "    runtime.register_function(" << psprecomp::hex32(label) << "u, &"
                    << generated_unit.name << ", \"" << generated_unit.name << "\");\n";
            }
        }
        out << "}\n} // namespace psprecomp\n";
        rewritten_units += write_text_if_changed(path, out.str()) ? 1u : 0u;
    }

    const auto registry_path = output_dir / "generated_registry.cpp";
    expected_cpp.insert(registry_path.filename());
    std::ostringstream registry;
    registry << "#include \"psprecomp/runtime.hpp\"\n#include <cstdint>\n\nnamespace psprecomp {\n";
    for (const auto &unit : units) registry << "void register_generated_unit_" << unit.bucket << "(Runtime &runtime);\n";
    registry << "\n";
    write_import_wrappers(registry, imports);
    write_patch_function(registry, patches);
    registry << "void register_generated_functions(Runtime &runtime) {\n";
    for (const auto &unit : units) registry << "    register_generated_unit_" << unit.bucket << "(runtime);\n";
    for (std::size_t i = 0; i < imports.size(); ++i) {
        registry << "    runtime.register_function(" << psprecomp::hex32(imports[i].stub_address)
                 << "u, &import_" << i << ", \"" << cpp_escape(imports[i].library)
                 << "::" << psprecomp::hex32(imports[i].nid) << "\");\n";
    }
    registry << "}\n} // namespace psprecomp\n";
    const bool registry_rewritten = write_text_if_changed(registry_path, registry.str());

    for (const auto &entry : std::filesystem::directory_iterator(output_dir)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".cpp" ||
            !entry.path().filename().string().starts_with("generated_")) continue;
        if (!expected_cpp.contains(entry.path().filename())) std::filesystem::remove(entry.path());
    }

    std::ostringstream report;
    report << "{\n"
           << "  \"mode\": \"automatic_global_cfg\",\n"
           << "  \"emission\": \"single_copy_basic_blocks\",\n"
           << "  \"partitioning\": \"fixed_executable_address_span\",\n"
           << "  \"discovered_function_seeds\": " << program.seeds.size() << ",\n"
           << "  \"unique_emitted_instructions\": " << program.covered_labels.size() << ",\n"
           << "  \"unique_registered_block_entries\": " << registered_entries << ",\n"
           << "  \"translation_units\": " << units.size() << ",\n"
           << "  \"rewritten_translation_units\": " << rewritten_units << ",\n"
           << "  \"registry_rewritten\": " << (registry_rewritten ? "true" : "false") << ",\n"
           << "  \"import_wrappers\": " << imports.size() << ",\n"
           << "  \"unit_span_bytes\": " << unit_span_bytes << "\n"
           << "}\n";
    write_text_if_changed(output_dir / "auto_codegen_report.json", report.str());

    std::cout << "Automatic global codegen completed\n"
              << "  function seeds:    " << program.seeds.size() << "\n"
              << "  emitted code PCs:  " << program.covered_labels.size() << "\n"
              << "  registered blocks: " << registered_entries << "\n"
              << "  source units:      " << units.size() << "\n"
              << "  rewritten units:   " << rewritten_units << "\n"
              << "  direct functions:  " << leaves.size() << " of " << classified_direct << " classified ("
              << strict_leaves << " leaves)" << (g_record_transfers ? ", off: transfers recorded" : "") << "\n" // P3P3DS
              << "  import wrappers:   " << imports.size() << "\n"
              << "  output:            " << output_dir.string() << "\n";
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    try {
        // P3P3DS: --no-transfer-records (any position) omits the per-transfer
        // rt.record_transfer diagnostics for size/speed-sensitive targets.
        {
            int out = 1;
            for (int i = 1; i < argc; ++i) {
                if (std::string_view(argv[i]) == "--no-transfer-records") g_record_transfers = false;
                else if (std::string_view(argv[i]) == "--extra-entry") {
                    if (++i == argc) throw psprecomp::Error("Missing --extra-entry address");
                    const std::string arg(argv[i]);
                    std::size_t end = 0;
                    const auto pc = std::stoull(arg, &end, 0);
                    if (end != arg.size() || pc > 0xFFFFFFFFu) throw psprecomp::Error("Invalid --extra-entry address");
                    g_extra_entries.push_back(static_cast<std::uint32_t>(pc));
                }
                else if (std::string_view(argv[i]) == "--native-leaves" && i + 1 < argc) load_native_leaves(argv[++i]);
                else if (std::string_view(argv[i]) == "--local-integer-leaves") g_local_integer_leaves = true;
                else if (std::string_view(argv[i]) == "--block-trace") g_block_trace = true;
                else argv[out++] = argv[i];
            }
            argc = out;
        }
        if (argc >= 4 && std::string_view(argv[2]) == "--auto") {
            if (argc > 7) {
                std::cerr << "Usage: psp_recomp <ELF> --auto <generated_dir> [load_base_hex] [unit_span_bytes] [patch_list] [--extra-entry address]\n";
                return 2;
            }
            const std::uint32_t load_base = argc >= 5
                ? static_cast<std::uint32_t>(std::stoul(argv[4], nullptr, 0))
                : psprecomp::kDefaultPspUserLoadBase;
            const std::uint32_t unit_span = argc >= 6
                ? static_cast<std::uint32_t>(std::stoul(argv[5], nullptr, 0))
                : 0x20000u;
            if (unit_span == 0u || (unit_span & 3u) != 0u) throw psprecomp::Error("unit_span_bytes must be non-zero and 4-byte aligned");
            return generate_auto(argv[1], argv[3], load_base, unit_span,
                                 argc >= 7 ? std::filesystem::path(argv[6]) : std::filesystem::path{});
        }
        if (argc == 4) return generate_manual(argv[1], argv[2], argv[3]);
        std::cerr << "Usage:\n"
                  << "  psp_recomp <ELF> <functions.csv> <generated_manifest.cpp>\n"
                  << "  psp_recomp <ELF> --auto <generated_dir> [load_base_hex] [unit_span_bytes] [patch_list] [--extra-entry address]\n"
                  << "    [--no-transfer-records [--local-integer-leaves]]\n";
        return 2;
    } catch (const std::exception &e) {
        std::cerr << "psp_recomp error: " << e.what() << "\n";
        return 1;
    }
}
