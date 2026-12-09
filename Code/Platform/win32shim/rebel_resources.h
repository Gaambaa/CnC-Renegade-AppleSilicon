/*
** Resource tables compiled into the program (outside Windows there is no resource section).
** Platform/resources/rc_dialogs.py turns .rc scripts into C++ files that register their
** resources here; FindResource/LoadResource/SizeofResource in the win32 shim look them up.
*/
#pragma once
#include <cstddef>

struct RebelResource {
  unsigned type; // RT_* ordinal
  unsigned id;   // resource ordinal
  const void *data;
  unsigned size;
};

struct RebelResourceTable {
  const RebelResource *entries;
  size_t count;
  RebelResourceTable *next;
};

// Safe during static initialization: only links the table into a list.
extern "C" void Rebel_Register_Resources(RebelResourceTable *table);
