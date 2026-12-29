# Same source set as libass.vcxproj, with the platform's font provider.
set(ft ${ASS}/freetype)
set(ft_files base/ftbase base/ftinit base/ftdebug base/ftbbox base/ftbitmap base/ftglyph
  base/ftmm base/ftstroke base/ftsynth base/fttype1 base/ftwinfnt autofit/autofit
  truetype/truetype type1/type1 cff/cff cid/type1cid type42/type42 winfonts/winfnt
  psaux/psaux psnames/psnames pshinter/pshinter sfnt/sfnt smooth/smooth raster/raster
  gzip/ftgzip lzw/ftlzw)
list(TRANSFORM ft_files PREPEND "${ft}/src/")
list(TRANSFORM ft_files APPEND ".c")
if(WIN32)
  list(APPEND ft_files ${ft}/builds/windows/ftsystem.c)
else()
  list(APPEND ft_files ${ft}/src/base/ftsystem.c)
endif()
add_library(vmod-ft STATIC ${ft_files})
target_include_directories(vmod-ft PUBLIC ${ft}/include PRIVATE ${ASS}/msvc/freetype)
target_compile_definitions(vmod-ft PRIVATE FT2_BUILD_LIBRARY VMOD_FT_GRID "FT_CONFIG_MODULES_H=<ftmodule_vsfm.h>")

file(GLOB fribidi CONFIGURE_DEPENDS "${ASS}/fribidi/lib/*.c")
add_library(vmod-bidi STATIC ${fribidi})
target_include_directories(vmod-bidi PUBLIC ${ASS}/fribidi/lib ${ASS}/msvc/fribidi)
target_compile_definitions(vmod-bidi PUBLIC FRIBIDI_LIB_STATIC PRIVATE HAVE_CONFIG_H)
add_library(vmod-hb STATIC ${ASS}/harfbuzz/src/harfbuzz.cc)
target_include_directories(vmod-hb PUBLIC ${ASS}/harfbuzz/src)
target_compile_definitions(vmod-hb PRIVATE HB_NO_PRAGMA_GCC_DIAGNOSTIC VMOD_HB_GRID)
if(EMSCRIPTEN)
  target_compile_definitions(vmod-hb PRIVATE HB_NO_MT HB_NO_MMAP HB_NO_OPEN)
endif()

file(GLOB libass CONFIGURE_DEPENDS "${ASS}/libass/*.c" "${ASS}/libass/c/*.c")
list(FILTER libass EXCLUDE REGEX "ass_(fontconfig|directwrite|coretext)\\.c$")
add_library(vmod-ass STATIC ${libass} ass_shape.c)
target_include_directories(vmod-ass PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${ASS}/libass)
target_compile_definitions(vmod-ass PRIVATE HAVE_CONFIG_H VMOD_HB_GRID)
target_link_libraries(vmod-ass PRIVATE vmod-ft vmod-bidi vmod-hb)
if(WIN32)
  target_sources(vmod-ass PRIVATE ${ASS}/libass/ass_directwrite.c)
  target_link_libraries(vmod-ass PRIVATE dwrite ole32 uuid)
elseif(APPLE)
  target_sources(vmod-ass PRIVATE ${ASS}/libass/ass_coretext.c)
  target_link_libraries(vmod-ass PRIVATE "-framework CoreText" "-framework CoreFoundation" "-framework CoreGraphics")
elseif(NOT EMSCRIPTEN)
  find_package(Fontconfig)
  if(Fontconfig_FOUND)
    target_sources(vmod-ass PRIVATE ${ASS}/libass/ass_fontconfig.c)
    target_compile_definitions(vmod-ass PRIVATE VMOD_FONTCONFIG)
    target_link_libraries(vmod-ass PRIVATE Fontconfig::Fontconfig)
  endif()
endif()

file(GLOB decoders CONFIGURE_DEPENDS "${SRC}/libpng/png*.c" "${SRC}/zstd/lib/common/*.c"
     "${SRC}/zstd/lib/decompress/*.c" "${SRC}/xz/*.c")
add_library(vmod-codecs STATIC ${decoders}
  ${SRC}/zlib/adler32.c ${SRC}/zlib/crc32.c ${SRC}/zlib/inffast.c
  ${SRC}/zlib/inflate.c ${SRC}/zlib/inftrees.c ${SRC}/zlib/zutil.c
  ${SRC}/zlib/deflate.c ${SRC}/zlib/trees.c)
target_include_directories(vmod-codecs PRIVATE ${SRC}/zlib)
target_compile_definitions(vmod-codecs PRIVATE PNG_ARM_NEON_OPT=0 PNG_INTEL_SSE_OPT=0
  XZ_DEC_SINGLE XZ_USE_CRC64 ZSTD_LEGACY_SUPPORT=0 ZSTD_DISABLE_ASM XXH_NAMESPACE=ZSTD_ DEBUGLEVEL=0)
