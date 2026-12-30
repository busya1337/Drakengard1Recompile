include("${CMAKE_CURRENT_LIST_DIR}/pinned_patch.cmake")

function(drakengard_generate_progressive_gs_types source_header output_dir)
    file(MAKE_DIRECTORY "${output_dir}/runtime/gs")
    file(READ "${source_header}" gs_progressive_types)
    drakengard_replace_pinned(gs_progressive_types
        "    GIF_FMT_DISABLED = 3,"
        "    GIF_FMT_IMAGE2 = 3,\n    GIF_FMT_DISABLED = GIF_FMT_IMAGE2,"
        "GIF IMAGE2 format name")
    drakengard_replace_pinned(gs_progressive_types
        "struct GSPresentationRequest\n{"
        "struct GSProgressiveSource\n{\n    uint64_t frame = 0;\n    uint32_t sourceFbp = 0, sourceFbw = 0;\n    uint8_t sourcePsm = 0;\n    uint32_t width = 0, height = 0;\n    uint32_t destFbp = 0, destFbw = 0;\n    uint8_t destPsm = 0;\n};\n\nstruct GSPresentationRequest\n{"
        "GS progressive source descriptor")
    drakengard_replace_pinned(gs_progressive_types
        "    bool hasPreferredSource = false;\n};"
        "    bool hasPreferredSource = false;\n    GSProgressiveSource progressiveSource{};\n    bool hasProgressiveSource = false;\n};"
        "GS progressive presentation request fields")
    drakengard_replace_pinned(gs_progressive_types
        "    bool usedPreferred = false;\n\n    explicit operator bool()"
        "    bool usedPreferred = false;\n    bool progressive = false;\n    uint64_t sourceFrame = 0;\n\n    explicit operator bool()"
        "GS progressive presentation result fields")
    drakengard_replace_pinned(gs_progressive_types
        "        return !pixels.empty() && width != 0u && height != 0u;"
        "        return (progressive || !pixels.empty()) && width != 0u && height != 0u;"
        "GS progressive frame with direct GPU presentation")
    file(CONFIGURE OUTPUT "${output_dir}/runtime/gs/gs_types.h"
        CONTENT "${gs_progressive_types}" @ONLY)
endfunction()
