// Wine compatibility for the optional visual touch feedback setting.
// Build with: x86_64-w64-mingw32-clang -shared -O2 -Wall -Wextra -o fgoa-window-feedback.dll fgoa-window-feedback.c
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0602
#include <windows.h>

static const char feedback_import[] = "SetWindowFeedbackSetting";

static BOOL WINAPI unsupported_feedback(HWND window, FEEDBACK_TYPE type,
                                       DWORD flags, UINT32 size, const void *setting)
{
    (void)window;
    (void)type;
    (void)flags;
    (void)size;
    (void)setting;
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
    return FALSE;
}

static IMAGE_THUNK_DATA *find_feedback_import(BYTE *base)
{
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
    const IMAGE_NT_HEADERS *pe = (const IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || pe->Signature != IMAGE_NT_SIGNATURE ||
        pe->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR_MAGIC)
        return NULL;

    const DWORD image_size = pe->OptionalHeader.SizeOfImage;
    const IMAGE_DATA_DIRECTORY imports = pe->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!imports.VirtualAddress || imports.VirtualAddress >= image_size ||
        imports.Size > image_size - imports.VirtualAddress)
        return NULL;

    const IMAGE_IMPORT_DESCRIPTOR *dlls = (const IMAGE_IMPORT_DESCRIPTOR *)(base + imports.VirtualAddress);
    const DWORD count = imports.Size / sizeof(*dlls);
    for (DWORD i = 0; i < count && dlls[i].Name; ++i) {
        const IMAGE_IMPORT_DESCRIPTOR *dll = &dlls[i];
        if (dll->Name > image_size - sizeof("USER32.dll") ||
            lstrcmpiA((const char *)(base + dll->Name), "USER32.dll") != 0 ||
            !dll->OriginalFirstThunk || !dll->FirstThunk ||
            dll->OriginalFirstThunk >= image_size || dll->FirstThunk >= image_size)
            continue;

        const IMAGE_THUNK_DATA *names = (const IMAGE_THUNK_DATA *)(base + dll->OriginalFirstThunk);
        IMAGE_THUNK_DATA *slots = (IMAGE_THUNK_DATA *)(base + dll->FirstThunk);
        DWORD name_count = (image_size - dll->OriginalFirstThunk) / sizeof(*names);
        DWORD slot_count = (image_size - dll->FirstThunk) / sizeof(*slots);
        for (DWORD j = 0; j < name_count && j < slot_count && names[j].u1.AddressOfData; ++j) {
            const ULONG_PTR name_rva = names[j].u1.AddressOfData;
            const size_t offset = FIELD_OFFSET(IMAGE_IMPORT_BY_NAME, Name);
            if (IMAGE_SNAP_BY_ORDINAL(name_rva) ||
                name_rva > image_size - offset - sizeof(feedback_import))
                continue;
            if (lstrcmpA((const char *)(base + name_rva + offset), feedback_import) == 0)
                return &slots[j];
        }
    }
    return NULL;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    (void)instance;
    (void)reserved;
    if (reason != DLL_PROCESS_ATTACH)
        return TRUE;

    WCHAR executable[MAX_PATH];
    DWORD length = GetModuleFileNameW(NULL, executable, ARRAYSIZE(executable));
    if (!length || length == ARRAYSIZE(executable))
        return TRUE;
    const WCHAR *basename = executable;
    for (const WCHAR *cursor = executable; *cursor; ++cursor)
        if (*cursor == L'\\')
            basename = cursor + 1;
    if (lstrcmpiW(basename, L"ago.exe") != 0)
        return TRUE;

    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!ntdll || !GetProcAddress(ntdll, "wine_get_version") ||
        (user32 && GetProcAddress(user32, feedback_import)))
        return TRUE;

    IMAGE_THUNK_DATA *slot = find_feedback_import((BYTE *)GetModuleHandleW(NULL));
    if (!slot)
        return TRUE;

    DWORD protection;
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection))
        return FALSE;
    ULONG_PTR previous = slot->u1.Function;
    slot->u1.Function = (ULONG_PTR)unsupported_feedback;

    DWORD unused;
    if (!VirtualProtect(slot, sizeof(*slot), protection, &unused)) {
        slot->u1.Function = previous;
        return FALSE;
    }

    static const char message[] = "Wine compatibility: optional window feedback disabled.\r\n";
    DWORD written;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), message, sizeof(message) - 1, &written, NULL);
    return TRUE;
}
