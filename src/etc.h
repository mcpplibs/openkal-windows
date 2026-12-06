// THE DIRECTORY THIS IMPLEMENTATION SUPPLIES AS `/etc' (0.23.4). etc.cpp says
// what it holds and when it is written.
#pragma once
#include "win.h"

namespace okw::etc {

// The directory, opened for the preopen table and made where it is absent:
// `openkal\etc' beneath the logon's local application data. Null where the
// logon names none or it cannot be made; the table is then as it was before.
void* open();

// Called by an operation of openkal.fs before it names something beneath
// `root'. Where `root' is the directory `open' gave, what it holds is brought
// up to date first; for any other directory this is one comparison.
void before(void* root);

}  // namespace okw::etc
