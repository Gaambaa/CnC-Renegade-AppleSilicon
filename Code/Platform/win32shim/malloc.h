/* Non-Windows port: stand-in for the MSVC <malloc.h>. */
#pragma once
#include <stdlib.h>
#include <alloca.h>
#include <malloc/malloc.h>
#define _msize(p) malloc_size(p)
