"""Small source patches needed to build with packaged offline dependencies."""

from pathlib import Path


_ORIGINAL = '''    set(FFMPEG_PREFIX_DIR "${CMAKE_BINARY_DIR}/ThirdParty/ffmpeg-prefix")
    set(FFMPEG_SOURCE_DIR "${FFMPEG_PREFIX_DIR}/src/ffmpeg_external")
    set(FFMPEG_INCLUDE_DIR "${FFMPEG_SOURCE_DIR}/include")
    set(FFMPEG_LIB_DIR "${FFMPEG_SOURCE_DIR}/bin")
    set(FFMPEG_BIN_DIR "${FFMPEG_SOURCE_DIR}/bin")

    ExternalProject_Add(ffmpeg_external
        URL "${FFMPEG_PREBUILT_URL}"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        PREFIX "${FFMPEG_PREFIX_DIR}"
        CONFIGURE_COMMAND ""
        BUILD_COMMAND ""
        INSTALL_COMMAND ""
        BUILD_BYPRODUCTS
        "${FFMPEG_LIB_DIR}/avcodec.lib"
        "${FFMPEG_LIB_DIR}/avformat.lib"
        "${FFMPEG_LIB_DIR}/avutil.lib"
        "${FFMPEG_LIB_DIR}/swresample.lib"
        "${FFMPEG_LIB_DIR}/swscale.lib"
    )
'''

_PATCHED = '''    # DRAKENGARD_OFFLINE_FFMPEG
    if(PS2X_OFFLINE_FFMPEG_DIR)
        set(FFMPEG_SOURCE_DIR "${PS2X_OFFLINE_FFMPEG_DIR}")
        set(FFMPEG_INCLUDE_DIR "${FFMPEG_SOURCE_DIR}/include")
        set(FFMPEG_LIB_DIR "${FFMPEG_SOURCE_DIR}/bin")
        set(FFMPEG_BIN_DIR "${FFMPEG_SOURCE_DIR}/bin")
        add_custom_target(ffmpeg_external)
    else()
        set(FFMPEG_PREFIX_DIR "${CMAKE_BINARY_DIR}/ThirdParty/ffmpeg-prefix")
        set(FFMPEG_SOURCE_DIR "${FFMPEG_PREFIX_DIR}/src/ffmpeg_external")
        set(FFMPEG_INCLUDE_DIR "${FFMPEG_SOURCE_DIR}/include")
        set(FFMPEG_LIB_DIR "${FFMPEG_SOURCE_DIR}/bin")
        set(FFMPEG_BIN_DIR "${FFMPEG_SOURCE_DIR}/bin")

        ExternalProject_Add(ffmpeg_external
            URL "${FFMPEG_PREBUILT_URL}"
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
            PREFIX "${FFMPEG_PREFIX_DIR}"
            CONFIGURE_COMMAND ""
            BUILD_COMMAND ""
            INSTALL_COMMAND ""
            BUILD_BYPRODUCTS
            "${FFMPEG_LIB_DIR}/avcodec.lib"
            "${FFMPEG_LIB_DIR}/avformat.lib"
            "${FFMPEG_LIB_DIR}/avutil.lib"
            "${FFMPEG_LIB_DIR}/swresample.lib"
            "${FFMPEG_LIB_DIR}/swscale.lib"
        )
    endif()
'''


def patch_offline_ffmpeg(recompiler_root: Path) -> None:
    path = Path(recompiler_root) / "ps2xRuntime/CMakeLists.txt"
    source = path.read_text(encoding="utf-8")
    if "# DRAKENGARD_OFFLINE_FFMPEG" in source:
        return
    if source.count(_ORIGINAL) != 1:
        raise ValueError(f"Expected exactly one pinned FFmpeg block in {path}")
    path.write_text(source.replace(_ORIGINAL, _PATCHED), encoding="utf-8")
