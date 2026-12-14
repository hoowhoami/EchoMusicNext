#pragma once
// Ubuntu 22.04/24.04 include the system protocol before Qt 6.12's bundled
// header with the same include guard. Qt only needs this opaque pointer type.
// Do not introduce a wl_fixes symbol dependency on older libwayland clients.
struct wl_fixes;
