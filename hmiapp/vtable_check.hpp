// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Before the app replaces slots of bmw::PluginApp's vtable, each must hold BMW's own function there, the one its
// exported symbol names. On another libAppFramework where a virtual function moved, the replaced slot would be called
// for something else at the first event and bring HmiMain3D down; the app is then not created at all (iDrive starts
// without it, as when the app is disabled). exportedVtable() asks it before anything of the class runs: BMW's
// constructor is not called on a library of another layout. The car's library passes: tests/test_hmiapp_load.cpp checks
// the same slots under QEMU; tests/test_vtable_check.cpp checks this rule.
#ifndef ENTRY_AAD_HMIAPP_VTABLE_CHECK_HPP
#define ENTRY_AAD_HMIAPP_VTABLE_CHECK_HPP

#include <dlfcn.h>
#include <link.h>
#include <stddef.h>

namespace evo {
namespace app {

struct VtableSlot {
    int index;       // in the vtable, from its address point
    void* function;  // the exported symbol's address (dlsym), nullptr when the library has none
};

// True when every slot holds its function; false at the first one that does not, or whose symbol is missing.
inline bool vtableSlotsHold(void* const* vtable, const VtableSlot* slots, int count) {
    if (!vtable) {
        return false;
    }
    for (int i = 0; i < count; ++i) {
        if (!slots[i].function || vtable[slots[i].index] != slots[i].function) {
            return false;
        }
    }
    return true;
}

// The address point of a class's vtable (what its objects carry), found by its exported name; nullptr unless the
// loader gives it exactly `bytes` and every slot holds. A longer one has a function the app's copy would lack.
inline void* const* exportedVtable(const char* name, size_t bytes, const VtableSlot* slots, int count) {
    void* const* const table = static_cast<void* const*>(dlsym(RTLD_DEFAULT, name));
    Dl_info info;
    void* entry = nullptr;
    if (!table || !dladdr1(table, &info, &entry, RTLD_DL_SYMENT) || !entry || info.dli_saddr != table ||
        static_cast<const ElfW(Sym)*>(entry)->st_size != bytes) {
        return nullptr;
    }
    void* const* const functions = table + 2;  // past the offset to top and the type info
    return vtableSlotsHold(functions, slots, count) ? functions : nullptr;
}

// bmw::PluginApp's vtable: 2 + 34 slots that the app copies, then the PluginAppHandler part. aa-supervisor --compat
// asks for the same size.
const size_t kPluginAppVtableBytes = 172;

}  // namespace app
}  // namespace evo

#endif
