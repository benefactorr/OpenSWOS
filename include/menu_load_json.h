/*
 * menu_load_json.h -- the JSON menu loader (src/menu_load_json.c, SDL builds).
 * See docs/MENUS.md: §2d for the compiled menus it installs, §10 for the menus
 * that exist only as JSON (the imported SWOS 2020 menus).
 */
#ifndef MENU_LOAD_JSON_H
#define MENU_LOAD_JSON_H

#include "swos_types.h"
#include "menu_symbols.h"

/* JSON menu object -> packed menu stream (docs/MENUS.md §0). Length, or -1. */
int      MenuJson_BuildPacked(const char *json, int len, uint8_t *out, int outcap);

/* The 47 compiled menus: byte-compare against JSON / overwrite in place. */
int      MenuJson_VerifyAll(void);
int      MenuJson_InstallAll(void);

/* Add a name -> address table searched after the generated menu_symbols registry.
 * The table must outlive every menu loaded from it. */
void     MenuJson_RegisterSymbols(const MenuSymbol *syms, int count);

/* A menu with no compiled counterpart, by path under data_json/menus/ without
 * ".json" (e.g. "swos2020/logInMenu"). Built once and cached; NULL if it cannot be. */
uint8_t *MenuJson_Load(const char *name);
#if defined(_WIN32) || defined(SWOS_ANDROID_BUILD)
int MenuJson_StaticCount(void);
const char *MenuJson_StaticName(int index);
uint8_t *MenuJson_StaticMenu(int index);
#endif

#if defined(SWOS_ANDROID_BUILD) || defined(_WIN32)
const char *MenuJson_PackedName(const uint8_t *menu);
const char *MenuJson_PackedSource(const uint8_t *menu);
#endif

/* Unpack such a menu into scratch memory and check the result against its JSON.
 * Mismatch count, or -1 if it would not load. */
int      MenuJson_VerifyDynamic(const char *name, int expectedEntries);

#endif /* MENU_LOAD_JSON_H */
