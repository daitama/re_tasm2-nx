// tasm-nx (2026-12-09): the game functions that tools/tasm_texture_heap.py, tasm_shadows.py, tasm_dlc.py and tasm_job_queue.py change in
// the generated code after the machine copies are made. A copy of one (its own, or inside another function's copy) would not
// have the change: tools/localize_native.py and tools/switch_hot_bulk.py leave out every address a source names, so this
// list keeps them out. tools/tasm_patched_check.py (the last step of post_codegen.py) stops when one got in.
// tasm2-nx (2026-12-09): TASM2's own list: tools/tasm_shadows.py's and tools/tasm_texture_heap.py's functions (the job queue's
// and the DLC tool's are not in this game or not moved: docs/tasm2-notes.md).
#pragma once
#include <cstdint>

inline constexpr uint32_t kTasmPatchedFunctions[] = {
    0x82919810, 0x82AA73D8, 0x829D6888, 0x829D6AF8,
    0x829EB340, 0x829EB9A0, 0x829EB608, 0x829EB490, 0x829EBA50, 0x829EC010, 0x829EBC18, 0x82135EA0, 0x82A2B9A0,
    // tasm2-nx (2026-12-10): tools/tasm_city_life.py's (the tile distances, the post effect switches).
    0x829378B8, 0x829E3650, 0x829D9BB0, 0x829C8210, 0x829C7AB8, 0x829C4548,
};
