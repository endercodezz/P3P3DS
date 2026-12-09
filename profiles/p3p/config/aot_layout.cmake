# ULUS-10512 whole-.text AOT layout for `psp_recomp --auto`.
#
# [VERIFIED] `psp_recomp profiles/p3p/game/eboot.elf --auto <dir> 0x08804000 16384`
# on ELF SHA-256 be2abbd43a4ae7ce5aa2f1f146083ffe0d924fc2eb1874e6fcdc21cba40d49db
# reports 21,965 function seeds, 751,674 emitted instruction PCs, 171,024
# registered block entries and 237 translation units (buckets 0..236), i.e.
# the same function list as experiments/p3p-analysis/p3p_report_functions_auto.csv.
# tools/verify_aot_layout.py fails the build if the generator disagrees.
#
# 16 KiB matches the runtime's shift-only unit index fast path
# (recomp/PSPRecomp/src/runtime.cpp, generated_unit_span_ == 16384u) and keeps
# every unit well under Runtime::kGeneratedUnitFastCapacity (512).
set(P3P_AOT_LOAD_BASE "0x08804000")
set(P3P_AOT_UNIT_SPAN "16384")
set(P3P_AOT_UNIT_COUNT 237)

# Units where the first battle spends its time: the New 3DS build and the P3P3DS
# Builder compile them for speed, the rest for size.
# [VERIFIED] PC runner --sample, first battle (vblanks 22165-32165): these 40
# units hold 85 % of the samples in generated code (docs/3DS_PLATFORM.md 8.5).
# Valid only for the span and load base above.
set(P3P_AOT_HOT_UNITS
    0000 0035 0038 0094 0096 0101 0103 0155 0156 0158
    0160 0161 0162 0163 0164 0165 0167 0168 0169 0170
    0171 0173 0176 0179 0181 0196 0197 0198 0199 0200
    0201 0209 0210 0211 0212 0213 0214 0215 0216 0219)
