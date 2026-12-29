#pragma once
#include "libass-vmod.h"

// The CSRI adapter uses the shared painter's native inverse-alpha convention
// and local PNG lookup. Neither is enabled for C/JS memory-only clients.
namespace vmod {
bool configureCsri(Vmod* ctx, const char* scriptPath);
}
