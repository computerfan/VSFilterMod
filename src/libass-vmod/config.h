/* Configuration for the bundled libass. Browser fonts are supplied in memory. */
#pragma once
#define CONFIG_LARGE_TILES 0
#define CONFIG_SOURCEVERSION "0.17.5"
#define HAVE_FSTAT 1
#define HAVE_STRDUP 1
#if defined(_WIN32)
#define CONFIG_DIRECTWRITE 1
#elif defined(__APPLE__)
#define CONFIG_CORETEXT 1
#elif defined(VMOD_FONTCONFIG)
#define CONFIG_FONTCONFIG 1
#endif
