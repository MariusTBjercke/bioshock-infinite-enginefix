// The patch for Infinite Advanced Configurator (game/configurator.c), part of game_standin.c. The mod itself is not
// needed: an empty DLL with its name, its two marks in the header and the few bytes that the patch looks at.
#pragma once

static float* g_mod_numbers;

static void fake_configurator(DWORD stamp)
{
    static unsigned char file[0x400];
    char path[MAX_PATH];
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)file;
    IMAGE_NT_HEADERS32* nt = (IMAGE_NT_HEADERS32*)(file + 0x40);
    IMAGE_SECTION_HEADER* s;
    static const float numbers[4] = { 1.25f, 0.1f, 0, 0 };
    static const unsigned char code[3] = { 0x0F, 0x59, 0x0D };
    unsigned char *mod, *at;
    HANDLE f;
    DWORD n;
    dos->e_magic = IMAGE_DOS_SIGNATURE; dos->e_lfanew = 0x40;
    nt->Signature = IMAGE_NT_SIGNATURE;
    nt->FileHeader.Machine = IMAGE_FILE_MACHINE_I386;
    nt->FileHeader.NumberOfSections = 1;
    nt->FileHeader.TimeDateStamp = stamp;
    nt->FileHeader.SizeOfOptionalHeader = sizeof nt->OptionalHeader;
    nt->FileHeader.Characteristics = IMAGE_FILE_DLL | IMAGE_FILE_EXECUTABLE_IMAGE | IMAGE_FILE_32BIT_MACHINE;
    nt->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC;
    nt->OptionalHeader.ImageBase = 0x50000000;
    nt->OptionalHeader.SectionAlignment = 0x1000;
    nt->OptionalHeader.FileAlignment = 0x200;
    nt->OptionalHeader.MajorOperatingSystemVersion = nt->OptionalHeader.MajorSubsystemVersion = 6;
    nt->OptionalHeader.SizeOfImage = 0x2DC000;
    nt->OptionalHeader.SizeOfHeaders = 0x200;
    nt->OptionalHeader.Subsystem = IMAGE_SUBSYSTEM_WINDOWS_GUI;
    nt->OptionalHeader.NumberOfRvaAndSizes = IMAGE_NUMBEROF_DIRECTORY_ENTRIES;
    s = IMAGE_FIRST_SECTION(nt);
    memcpy(s->Name, ".text", 5);
    s->VirtualAddress = 0x1000; s->Misc.VirtualSize = 0x2DB000; s->PointerToRawData = 0x200; s->SizeOfRawData = 0x200;
    s->Characteristics = IMAGE_SCN_CNT_INITIALIZED_DATA | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE;
    sprintf_s(path, MAX_PATH, "%s\\InfiniteAdvancedConfigurator.asi", g_folder);
    f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE || !WriteFile(f, file, sizeof file, &n, NULL)) exit(1);
    CloseHandle(f);
    mod = (unsigned char*)LoadLibraryA(path);
    if (!mod) { printf("cannot load the empty mod (%lu)\n", GetLastError()); exit(1); }
    at = mod + 0x19A610;
    memcpy(at, numbers, sizeof numbers);
    memcpy(mod + 0x5E7B5, code, sizeof code);
    memcpy(mod + 0x5E7B8, &at, sizeof at);
    VirtualProtect(at, 16, PAGE_READONLY, &n);     // as in the mod
    g_mod_numbers = (float*)at;
}

static int mod_reach_is(double v) { return fabs(g_mod_numbers[1] - v) < 1e-6 && g_mod_numbers[0] == 1.25f && !g_mod_numbers[2] && !g_mod_numbers[3]; }

// [dlaa] small_scene=1 with the mod, a version of it that is not known, or switched off in the ini.
static int with_configurator(DWORD stamp, int on)
{
    enum { W = 768, H = 432, SMALL_W = 512, SMALL_H = 288 };
    scene s;
    eye e = look_from(500, 100, 0, 0.4, 0.1, 82, W, H);
    char path[MAX_PATH];
    UINT hud;
    int i, known = stamp == 0x6B248279 && on;
    game_build();
    small_ini(1, "small_scene=1");
    if (!on) {
        sprintf_s(path, MAX_PATH, "%s\\bioshock_infinite_dlaa.ini", g_folder);
        WritePrivateProfileStringA("compatibility", "advanced_configurator", "0", path);
    }
    fake_configurator(stamp);
    load_plugin();
    small_open(&s, W, H);
    hud = small_frame(&s, next_shot(e));
    small_run(&s, e, 6, SMALL_W, SMALL_H, hud);
    check("the scene is small", is_small(next_shot(e), SMALL_W, SMALL_H));
    if (!known) {
        check(on ? "another version of the mod: left alone, with one line in the log" : "switched off in the ini: left alone, without a word",
              mod_reach_is(0.1) && log_count("configurator:") == on && log_has("another version") == on);
        return g_failed;
    }
    check("the mod's VBAO looks 2/3 as far, its other numbers are untouched", mod_reach_is(0.1 / 1.5) && log_count("configurator:") == 1);
    rt_switch(0);
    for (i = 0; i < 6; i++) small_frame(&s, next_shot(e));
    check("switched off: the mod has its own number back", mod_reach_is(0.1f));
    rt_switch(1);
    for (i = 0; i < 6; i++) small_frame(&s, next_shot(e));
    check("switched on again", mod_reach_is(0.1 / 1.5));
    return g_failed;
}
static int configurator_known(void) { return with_configurator(0x6B248279, 1); }
static int configurator_other(void) { return with_configurator(0x6B248280, 1); }
static int configurator_off(void) { return with_configurator(0x6B248279, 0); }
