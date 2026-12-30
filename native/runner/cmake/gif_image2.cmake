include("${CMAKE_CURRENT_LIST_DIR}/pinned_patch.cmake")

function(drakengard_enable_gif_image2_frontend source_var)
    drakengard_replace_pinned(${source_var}
        "if (imageFlg != GIF_FMT_IMAGE || imageNloop == 0u)"
        "if ((imageFlg != GIF_FMT_IMAGE && imageFlg != GIF_FMT_IMAGE2) || imageNloop == 0u)"
        "GS native GIF IMAGE2 upload")
    drakengard_replace_pinned(${source_var}
        "else if (flg == GIF_FMT_IMAGE)\n        {"
        "else if (flg == GIF_FMT_IMAGE || flg == GIF_FMT_IMAGE2)\n        {"
        "GS GIF IMAGE2 transfer")
    set("${source_var}" "${${source_var}}" PARENT_SCOPE)
endfunction()

function(drakengard_enable_gif_image2_arbiter source_var)
    drakengard_replace_pinned(${source_var}
        "return flg == 2u;"
        "return flg == 2u || flg == 3u;"
        "GIF arbiter IMAGE2 priority")
    set("${source_var}" "${${source_var}}" PARENT_SCOPE)
endfunction()

function(drakengard_enable_gif_image2_memory source_var)
    drakengard_replace_pinned(${source_var}
        "if (gifTagFlg(imageTagLo) != GIF_FMT_IMAGE)"
        "if (gifTagFlg(imageTagLo) != GIF_FMT_IMAGE && gifTagFlg(imageTagLo) != GIF_FMT_IMAGE2)"
        "EE DMA native GIF IMAGE2 upload")
    set("${source_var}" "${${source_var}}" PARENT_SCOPE)
endfunction()
