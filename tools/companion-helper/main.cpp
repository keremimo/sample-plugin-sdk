// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// sample-companion-helper: the process companion screens run in, for a host that would rather not start its own
// binary again. Start it with CompanionHost(path_to_this, {}); it takes the socket on fd 3 and the shared block on fd 4.
#include <sample_host/companion_host.h>

int main() { return sample_host::companion_helper_main(); }
