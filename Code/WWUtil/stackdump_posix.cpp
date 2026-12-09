/*
**	Command & Conquer Renegade(tm)
**	Copyright 2025 Electronic Arts Inc.
**	Copyright 2025 CnC Rebel Developers.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// cStackDump for non-Windows platforms, using execinfo backtraces.

#include "stackdump.h"

#include <cstdlib>
#include <execinfo.h>

#include "wwdebug.h"

void cStackDump::Print_Call_Stack() {
  void *frames[64];
  int count = backtrace(frames, 64);
  char **symbols = backtrace_symbols(frames, count);
  WWDEBUG_SAY(("Call stack:\n"));
  for (int i = 1; i < count; ++i) { // skip this function
    WWDEBUG_SAY(("  %s\n", symbols ? symbols[i] : "?"));
  }
  free(symbols);
}
