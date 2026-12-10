#include "p3p3ds/kernel_state.hpp"
#include "p3p3ds/hle/hle_modules.hpp"
#include "psprecomp/runtime.hpp"
#include "psprecomp/elf32.hpp"
#include "p3p3ds/ge/async_renderer.hpp"
#include <filesystem>
#include <iostream>
#include <thread>
#include <vector>
#include <cmath>
static int failures;
#define CHECK(x) do { if(!(x)) {std::cerr << __LINE__ << ": " << #x << "\n"; ++failures;} } while(0)
using namespace p3p3ds::hle;

// #150: display lists on the GE worker. The same lists, run in the GE call or
// on a worker thread, give the same draws (with the registers, matrices and
// CLUT each one saw), the same finish callbacks in the same order, the same
// list states and the same stop; on the worker the callbacks and the stop
// arrive at the next GE call, here sceGeDrawSync.
namespace {
struct GeRecorder final : p3p3ds::ge::GeRenderer {
    std::vector<std::uint64_t> log;
    p3p3ds::ge::DrawStats s;
    void note(const p3p3ds::ge::GeRegisters &r, std::uint64_t what) {
        std::uint64_t h=0xCBF29CE484222325ull^what;
        auto mix=[&h](const void *p,std::size_t n){ const auto *b=static_cast<const std::uint8_t *>(p); for(std::size_t i=0;i<n;++i) h=(h^b[i])*0x100000001B3ull; };
        mix(r.reg.data(),sizeof r.reg); mix(r.bone.data(),sizeof r.bone); mix(r.world.data(),sizeof r.world);
        mix(r.view.data(),sizeof r.view); mix(r.proj.data(),sizeof r.proj); mix(r.clut.data(),sizeof r.clut);
        log.push_back(h);
    }
    void draw(psprecomp::GuestMemory &,const p3p3ds::ge::GeRegisters &r,p3p3ds::ge::Prim p,std::uint32_t c,std::uint32_t v,std::uint32_t i) override {
        note(r,(static_cast<std::uint64_t>(p)<<56)^(static_cast<std::uint64_t>(c)<<32)^v^(static_cast<std::uint64_t>(i)<<8));
    }
    void transfer(psprecomp::GuestMemory &,const p3p3ds::ge::GeRegisters &r) override { note(r,0x7777u); }
    void sync() override { log.push_back(0x5555u); }
    const p3p3ds::ge::DrawStats &stats() const override { return s; }
};
// state_version of each draw (#158).
struct VersionRecorder final : p3p3ds::ge::GeRenderer {
    std::vector<std::uint64_t> versions;
    p3p3ds::ge::DrawStats s;
    void draw(psprecomp::GuestMemory &,const p3p3ds::ge::GeRegisters &r,p3p3ds::ge::Prim,std::uint32_t,std::uint32_t,std::uint32_t) override { versions.push_back(r.state_version); }
    void transfer(psprecomp::GuestMemory &,const p3p3ds::ge::GeRegisters &) override {}
    void sync() override {}
    const p3p3ds::ge::DrawStats &stats() const override { return s; }
};
std::vector<std::uint32_t> g_finish_log; // (token, end pc) of each finish callback
void finish_handler(psprecomp::Runtime &, psprecomp::AllegrexContext &c) {
    g_finish_log.push_back(c.gpr[4]); g_finish_log.push_back(c.gpr[6]); c.pc=c.gpr[31];
}
struct ListRun { std::vector<std::uint64_t> draws; std::vector<std::uint32_t> finishes, outcome; std::string stop; };
ListRun run_lists(bool on_worker) {
    std::thread worker; // outlives g, whose AsyncRenderer joins it
    psprecomp::Runtime r; GeManager g; auto &m=r.memory();
    g_finish_log.clear();
    auto recorder=std::make_unique<GeRecorder>(); GeRecorder *rec=recorder.get();
    if(on_worker) {
        p3p3ds::ge::WorkerHooks hooks;
        hooks.start=[&worker](void (*entry)(void *),void *arg){ worker=std::thread(entry,arg); return true; };
        hooks.join=[&worker]{ if(worker.joinable()) worker.join(); };
        hooks.pause=[]{ std::this_thread::yield(); };
        auto async=std::make_unique<p3p3ds::ge::AsyncRenderer>(std::move(recorder),0,std::move(hooks));
        CHECK(async->threaded());
        g.run_lists_on(async.get());
        g.set_renderer(std::move(async));
    } else {
        g.set_renderer(std::move(recorder));
    }
    r.register_function(0x08900000u,&finish_handler,"finish_handler");
    // libgu-style callback block: signal, signal arg, finish, finish arg.
    m.store32(0x08880000u,0); m.store32(0x08880004u,0); m.store32(0x08880008u,0x08900000u); m.store32(0x0888000Cu,0x1234u);
    const int cb=g.set_callback(m,0x08880000u); CHECK(cb==0);
    auto put=[&m](std::uint32_t at,std::initializer_list<std::uint32_t> words){ for(auto w:words){ m.store32(at,w); at+=4; } };
    // A: base, vertex type and address, world and bone matrices, CLUT, a call into B's subroutine, FINISH.
    put(0x08810000u,{0x10080000u,0x1200019Cu,0x01820000u,0x3A000000u,0x3B3F8000u,0x3B000000u,0x3B000000u,0x3B000000u,
                     0x3B3F8000u,0x3B000000u,0x3B000000u,0x3B000000u,0x3B3F8000u,0x3B400000u,0x3B410000u,0x3B420000u,
                     0x2A000000u,0x2B3F0000u,0x2B3E8000u,0xB0870000u,0xB1080000u,0xC4000002u,0x04030006u,
                     0x0A811000u,0x04040003u,0x0F000007u,0x0C000000u});
    put(0x08870000u,{0x11223344u,0x55667788u,0x99AABBCCu,0xDDEEFF00u,0x01020304u,0x05060708u,0x090A0B0Cu,0x0D0E0F10u,
                     0x11121314u,0x15161718u,0x191A1B1Cu,0x1D1E1F20u,0x21222324u,0x25262728u,0x292A2B2Cu,0x2D2E2F30u});
    put(0x08811000u,{0x21000001u,0x22000001u,0x04060004u,0x0B000000u});
    // C: built in two steps behind a stall address.
    put(0x08813000u,{0x1200011Cu,0x01830000u,0x04030003u,0x3C000000u,0x3D3F8000u,0x04040006u,0x0F000009u,0x0C000000u});
    // D: RET with an empty call stack stops the run.
    put(0x08814000u,{0x0B000000u});
    ListRun out;
    auto status=[&](int id){ const auto *l=g.find(id); out.outcome.push_back(l?static_cast<std::uint32_t>(l->status):99u);
                             out.outcome.push_back(l?static_cast<std::uint32_t>(l->commands):0u); };
    const int a=g.enqueue_list(r,0x08810000u,0,cb,0);
    m.store32(0x08860000u,0xABCDu); // the game goes on meanwhile (away from the list)
    CHECK(g.sync(r,0,0,true)==0);
    out.outcome.push_back(static_cast<std::uint32_t>(g_finish_log.size())); // the callback ran before DrawSync returned
    status(a);
    const int b=g.enqueue_list(r,0x08810000u,0,cb,0);
    const int c=g.enqueue_list(r,0x08813000u,0x08813014u,cb,0); // stalls at its 6th word
    CHECK(g.sync(r,c,1)==3);
    status(b); status(c);
    CHECK(g.update_stall(r,c,0x08813040u)==0);
    CHECK(g.sync(r,0,0,true)==0);
    status(c);
    g.settle(r); out.outcome.push_back(g.registers().reg[0x22]); // sceGeGetCmd reads after the lists ran
    const int d=g.enqueue_list(r,0x08814000u,0,cb,0);
    g.sync(r,0,1,true);
    status(d);
    out.draws=rec->log; out.finishes=g_finish_log; out.stop=r.stopped()?r.stop_reason():"";
    return out;
}
} // namespace
int main() {
    {
        psprecomp::Runtime r; p3p3ds::KernelState k; register_all_hle_modules(r,k); auto &c=r.cpu(); auto &m=r.memory();
        m.store32(0x08800000,0x12345678); c.gpr[4]=0x08800010; c.gpr[5]=0x08800000; c.gpr[6]=4;
        r.invoke_import("Kernel_Library",0x1839852A,c);
        CHECK(m.load32(0x08800010)==0x12345678); CHECK(c.gpr[2]==0x08800010);
        c.gpr[4]=0;c.gpr[5]=480;c.gpr[6]=272;r.invoke_import("sceDisplay",0x0E20F177,c);
        c.gpr[4]=0x04088000;c.gpr[5]=512;c.gpr[6]=3;c.gpr[7]=1;r.invoke_import("sceDisplay",0x289D82FE,c);
        c.gpr[4]=0x08800020;c.gpr[5]=0x08800024;c.gpr[6]=0x08800028;c.gpr[7]=1;
        r.invoke_import("sceDisplay",0xEEDA2E54,c);
        CHECK(m.load32(0x08800020)==0x04088000); CHECK(m.load32(0x08800024)==512); CHECK(m.load32(0x08800028)==3);
        // Wait APIs take no pointers; poisoned argument registers must not be dereferenced.
        // They block the current thread until the next virtual vblank; with a
        // single thread the clock advances to that deadline immediately.
        k.threads().init_root_thread("root",0x08804000u,0x09FFFF00u,0u);
        c.gpr[31]=0x08804100u;
        c.gpr[4]=c.gpr[5]=c.gpr[6]=0xDEADBEEF;
        for(auto nid:{0x36CDFADEu,0x8EB9EC49u,0x984C27E7u,0x46F186C3u}) r.invoke_import("sceDisplay",nid,c);
        CHECK(!r.stopped()); CHECK(m.load32(0x08800020)==0x04088000);
        r.invoke_import("sceDisplay",0x9C6EAAD7,c); CHECK(c.gpr[2]==4);
        r.invoke_import("sceDisplay",0x9C6EAAD7,c); CHECK(c.gpr[2]==4);
        c.gpr[4]=3;r.invoke_import("sceDisplay",0x77ED8B3A,c);CHECK(c.gpr[2]==0);
        r.invoke_import("sceDisplay",0x9C6EAAD7,c);CHECK(c.gpr[2]==7);
        CHECK(k.threads().vblank_count()==7u); CHECK(c.pc==0x08804100u); // plus 1us per syscall
        r.invoke_import("sceDisplay",0xDBA6C4C4,c); CHECK(std::abs(c.fpr[0]-59.94006f)<0.001f);
        r.invoke_import("sceDisplay",0x7ED59BC4,c); CHECK(c.gpr[2]==0);
    }
    {
        // state_version moves only when the render state really changes (#158):
        // re-sent equal values (registers, matrix elements) keep it, new ones move it.
        psprecomp::Runtime r; GeManager g; auto &m=r.memory(); const unsigned a=0x08802000;
        auto rec=std::make_unique<VersionRecorder>(); VersionRecorder *v=rec.get(); g.set_renderer(std::move(rec));
        const unsigned words[]={0x1200011Cu,0xC9000001u,0x3A000000u,0x3B3F8000u,0x04030003u,              // state, world[0] = 1, draw 0
                                0x1200011Cu,0xC9000001u,0x3A000000u,0x3B3F8000u,0x04030003u,              // the same again: draw 1
                                0xC9000002u,0x04030003u,                                                  // new TFUNC: draw 2
                                0x3A000000u,0x3B400000u,0x04030003u,                                      // new world[0]: draw 3
                                0xC4000000u,0x04030003u,                                                  // LOADCLUT always: draw 4
                                0x0F000000u,0x0C000000u};
        for(unsigned i=0;i<sizeof words/4;++i) m.store32(a+4*i,words[i]);
        g.enqueue_list(r,a,0,-1,0); CHECK(g.sync(r,0,0,true)==0);
        CHECK(v->versions.size()==5u);
        if(v->versions.size()==5u) {
            CHECK(v->versions[1]==v->versions[0]);
            CHECK(v->versions[2]>v->versions[1]);
            CHECK(v->versions[3]>v->versions[2]);
            CHECK(v->versions[4]>v->versions[3]);
        }
    }
    {
        psprecomp::Runtime r; GeManager g; auto &m=r.memory(); const unsigned a=0x08800000;
        const unsigned words[]={0xD2000003,0x9D000200,0x9C000000,0x9F000200,0x9E110000,0x0F000000,0x0C000000};
        for(unsigned i=0;i<7;++i)m.store32(a+4*i,words[i]);
        const auto id=g.enqueue_list(r,a,a,-1,0); CHECK(g.find(id)->commands==0); CHECK(g.sync(r,id,1)==3);
        CHECK(g.update_stall(r,id,a+8)==0); CHECK(g.find(id)->commands==2); CHECK(g.find(id)->pc==a+8);
        CHECK(g.update_stall(r,id,a+8)==0); CHECK(g.find(id)->commands==2);
        CHECK(g.update_stall(r,id,a+28)==0); CHECK(g.find(id)->commands==7); CHECK(g.sync(r,id,1)==0);
        CHECK(g.find(id)->completions==1); g.pump(r); CHECK(g.find(id)->completions==1);
        CHECK(g.state().color_address()==0x04000000); CHECK(g.state().color_stride()==512); CHECK(g.state().format()==3);
        CHECK(g.state().depth_address()==0x04110000); CHECK(g.state().depth_stride()==512);
        CHECK(m.vram_writes().operations==0);
        const auto second=g.enqueue_list(r,a,a,-1,0); CHECK(second!=id);
        CHECK(g.update_stall(r,999,a)<0); CHECK(g.sync(r,999,1)<0); CHECK(g.sync(r,id,2)<0);
        CHECK(g.sync(r,0,1,true)==3);
        g.sync(r,second,0); CHECK(r.stopped()); CHECK(g.find(second)->completions==0);
    }
    {
        psprecomp::Runtime r; GeManager g; auto &m=r.memory();
        m.store32(0x08800000,0x0F000000); m.store32(0x08800004,0x0C000000);
        m.store32(0x08800100,16); m.store32(0x08800104,0); m.store32(0x08800108,32); m.store32(0x0880010C,0x08800200);
        const auto id=g.enqueue_list(r,0x08800000,0,-1,0x08800100);
        CHECK(id>0); CHECK(g.find(id)->stack_count==32); CHECK(g.find(id)->stack_address==0x08800200);
        CHECK(g.find(id)->status==GeStatus::Completed);
    }
    {
        psprecomp::Runtime r; GeManager g; r.memory().store32(0x08800000,0x0B000000);
        int id=g.enqueue_list(r,0x08800000,0,-1,0); CHECK(r.stopped()); CHECK(g.find(id)->completions==0);
        CHECK(r.stop_reason().find("RET")!=std::string::npos);
    }
    {
        psprecomp::Runtime r; auto &m=r.memory(); m.store32(0x04000000,0); m.aot_store16(0x44000004,0);
        m.aot_fast_view().aot_store8(0x04000006,1);
        CHECK(m.vram_writes().operations==3); CHECK(m.vram_writes().bytes==7); CHECK(m.vram_writes().changed==1);
        CHECK(m.vram_writes().minimum==0x04000000); CHECK(m.vram_writes().maximum==0x04000006);
    }
    {
        const auto direct=run_lists(false), worker=run_lists(true);
        CHECK(direct.draws.size()>=8); CHECK(direct.finishes.size()==6); CHECK(direct.stop.find("RET")!=std::string::npos);
        // Renderer syncs ("done with guest memory for now") also come from GE
        // calls with nothing to run, which the worker skips: compare the draws,
        // and require a sync after the last one.
        auto draws_only=[](std::vector<std::uint64_t> v){ std::erase(v,0x5555u); return v; };
        CHECK(draws_only(worker.draws)==draws_only(direct.draws)); CHECK(worker.draws.back()==0x5555u);
        CHECK(worker.finishes==direct.finishes);
        CHECK(worker.outcome==direct.outcome); CHECK(worker.stop==direct.stop);
    }
    if (!std::filesystem::exists("profiles/p3p/game/eboot.elf")) {
        std::cout << "SKIP: local ELF absent (tools/prepare_game.py)\n";
        return failures ? 1 : 77;
    } else {
        // Real local ELF reset list, followed by the 29-word captured setup fixture.
        psprecomp::Runtime r; GeManager g;
        auto elf=psprecomp::Elf32Image::from_file("profiles/p3p/game/eboot.elf");
        (void)elf.load_and_relocate(r.memory());
        int reset=g.enqueue_list(r,0x08BB40D4,0,-1,0);
        CHECK(!r.stopped()); CHECK(g.find(reset)->commands==212); CHECK(g.find(reset)->completions==1);
        const unsigned words[]={0xE2001D0C,0xE300F3E2,0xE4000C1D,0xE500E2F3,0x36001010,0x53000007,0x5B3F8000,0x483F8000,0x493F8000,
            0xD2000001,0x9D0001E0,0x9C000000,0xD2000003,0x9D000200,0x9C000000,0x9F000200,0x9E110000,
            0x4C007100,0x4D007780,0x42437000,0x43C30800,0x45450000,0x46450000,0x44C69C40,0x4746EA60,
            0xD6002710,0xD700C350,0x0F000000,0x0C000000};
        for(unsigned i=0;i<29;++i)r.memory().store32(0x08D14600+i*4,words[i]);
        int id=g.enqueue_list(r,0x48D14600,0x48D14600,-1,0); CHECK(g.find(id)->commands==0);
        CHECK(g.update_stall(r,id,0x48D14674)==0); CHECK(g.find(id)->commands==29);
        CHECK(g.state().color_address()==0x04000000); CHECK(g.state().depth_address()==0x04110000);
        CHECK(g.state().color_stride()==512); CHECK(g.state().depth_stride()==512); CHECK(g.state().format()==3);
        CHECK(r.memory().vram_writes().operations==0); CHECK(!r.stopped());
    }
    std::cout << "graphics checks failures=" << failures << "\n"; return failures?1:0;
}
