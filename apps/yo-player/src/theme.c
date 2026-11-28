// theme.c - yo-player's palette and its themes.txt file (see theme.h). The file format and the parsing
// live in simple-lib-app's theme-registry; this file is the built-in palette, the field table that maps
// its colours onto "key=" lines, and the two file paths.

#include "theme.h"
#include "app-paths.h"
#include "theme-registry.h"
#include "vfs.h"                // readFile / makeDir / fileExists
#include "settings-file.h"      // findSettingValue
#include "dbg.h"                // logInfo / logError
#include <string.h>             // strstr: spotting a themes.txt from an older version
#include <stdio.h>              // snprintf: the runtime paths
#include "settings.h"           // (Test 33) saveThemeSetting: Settings > Design

// Paths are built at runtime from the directory migrateAppData settled on (see app-paths.h). Compiling
// them from YO_DATA_DIR looked identical and was wrong: on this console that folder cannot be created, so
// the theme file was written to - and read from - a directory that does not exist.
static char themesPath[96], themesBackup[96], settingsPath[96];

#define SETTINGS_BUFFER 4096

// TEE: the app's own palette. Since V3.1.1 Test 33 it is gold on a warm black (TEE, 2026-11-29, after the mockups and
// RPCS3 pictures of the night before: "füg das ein aber als standard design blau soll optional auswählbar sein"). The
// gold leans yellow - hue about 43 degrees, never towards orange: the warm near-black with TEE orange of v1.0 - v2.0
// ("Ember") went in V3.0.0 because people took the app for, or joked about it as, an adult site's look. The tokens are
// Ember's (UEBERGABE 3.1/3.2) with the same jobs and the same lightness steps as the blue below: the accent is #E8C060,
// the grounds lean warm, the text is an ivory white, the hairlines are gold. The LIVE badge stays red and the
// letterbox black.
static const Theme themeTee = {
   .appBg            = 0xFF0B0A08,
   .surface          = 0xFF231F17,
   .accent           = 0xFFE8C060,
   .focusBorder      = 0xFFE8C060,
   .focusGlow        = 0x73E8C060,
   .textPrimary      = 0xFFF7F1E3,
   .textSecondary    = 0xFFCBBDA2,   // as close to primary as the blue's, for the TV (see the blue's note below)
   .badgeFill        = 0xD60B0906,
   .scrim            = 0xD90A0806,
   .rowHighlight     = 0x33E8C060,
   .seekTrack        = 0x4DF7F1E3,
   .seekNotch        = 0xFF0B0A08,
   .watchedThumbTint = 0xFF8C8C8C,
   .surface1         = 0xFF15130F,
   .surface3         = 0xFF2F291E,
   .textTertiary     = 0xFFA39780,
   .accentSoft       = 0x33E8C060,
   .accentText       = 0xFFF5D88A,
   .onAccent         = 0xFF1A1407,
   .live             = 0xFFE5484D,
   .knobGlow         = 0x80E8C060,
   .hintFill         = 0x1FF7F1E3,
   .hintFillOnVideo  = 0x24F7F1E3,
   .chipOnVideo      = 0xB80D0B08,
   .panelOnVideo     = 0xDB0D0B08,
   .progressTrack    = 0x47F7F1E3,
   .hairline         = 0x24E8C060,
   .gradientBase     = 0xFF060504,
   .letterbox        = 0xFF000000,
   .focusThickness   = 4,
};

// TEE's blue of V3.0.0 - V3.1.1 Test 32 (Variant B of TEE's three mockups, 2026-11-11), now Settings > Design's other
// choice ("tee-blue"): themes.txt carries it as a block of its own, and this copy stands in should that block be
// missing. The accent is #38BDF8, the grounds lean blue, the text is a cool off-white.
static const Theme themeTeeBlue = {
   .appBg            = 0xFF091117,
   .surface          = 0xFF162A35,
   .accent           = 0xFF38BDF8,
   .focusBorder      = 0xFF38BDF8,
   .focusGlow        = 0x7338BDF8,
   .textPrimary      = 0xFFF0F7FB,
   // Secondary text carries the button hints, the "Latest:" lines and every settings value, and it was
   // measured unreadable on the user's TV at 18px. A television is dimmer and further away than the
   // monitor this was picked on, so secondary sits much closer to primary here than a desktop palette
   // would put it - legibility first, hierarchy second (the blue one keeps Ember's lightness).
   .textSecondary    = 0xFFB0C2CF,
   .badgeFill        = 0xD6060B0F,
   .scrim            = 0xD906090D,
   .rowHighlight     = 0x3338BDF8,
   .seekTrack        = 0x4DF0F7FB,
   .seekNotch        = 0xFF091117,
   .watchedThumbTint = 0xFF8C8C8C,   // 55 % brightness, opaque so the focus ring can't bleed through a watched tile
   .surface1         = 0xFF0F1B23,
   .surface3         = 0xFF1F3846,
   .textTertiary     = 0xFF8DA4B3,   // only at 20 px or more, for the same reason as textSecondary above
   .accentSoft       = 0x3338BDF8,
   .accentText       = 0xFF7DD3FC,
   .onAccent         = 0xFF04121A,
   .live             = 0xFFE5484D,
   .knobGlow         = 0x8038BDF8,
   .hintFill         = 0x1FF0F7FB,
   .hintFillOnVideo  = 0x24F0F7FB,
   .chipOnVideo      = 0xB80A141A,
   .panelOnVideo     = 0xDB0A141A,
   .progressTrack    = 0x47F0F7FB,
   .hairline         = 0x14F0F7FB,
   .gradientBase     = 0xFF05090D,
   .letterbox        = 0xFF000000,   // video bars stay black whatever the theme: a tinted bar reads as part of the picture
   .focusThickness   = 4,
};

// every colour field by name, so a themes.txt "key=value" line maps straight onto the struct.
// focusThickness is not user-tunable - a block inherits the built-in's value via the seed copy. The keys
// added in v1.0 come last, so the lines an older file already had keep their order.
static const ThemeColorField COLOR_FIELDS[] = {
   { "appBg",            offsetof(Theme, appBg)            },
   { "surface",          offsetof(Theme, surface)          },
   { "accent",           offsetof(Theme, accent)           },
   { "focusBorder",      offsetof(Theme, focusBorder)      },
   { "focusGlow",        offsetof(Theme, focusGlow)        },
   { "textPrimary",      offsetof(Theme, textPrimary)      },
   { "textSecondary",    offsetof(Theme, textSecondary)    },
   { "badgeFill",        offsetof(Theme, badgeFill)        },
   { "scrim",            offsetof(Theme, scrim)            },
   { "rowHighlight",     offsetof(Theme, rowHighlight)     },
   { "seekTrack",        offsetof(Theme, seekTrack)        },
   { "seekNotch",        offsetof(Theme, seekNotch)        },
   { "watchedThumbTint", offsetof(Theme, watchedThumbTint) },
   { "surface1",         offsetof(Theme, surface1)         },
   { "surface3",         offsetof(Theme, surface3)         },
   { "textTertiary",     offsetof(Theme, textTertiary)     },
   { "accentSoft",       offsetof(Theme, accentSoft)       },
   { "accentText",       offsetof(Theme, accentText)       },
   { "onAccent",         offsetof(Theme, onAccent)         },
   { "live",             offsetof(Theme, live)             },
   { "knobGlow",         offsetof(Theme, knobGlow)         },
   { "hintFill",         offsetof(Theme, hintFill)         },
   { "hintFillOnVideo",  offsetof(Theme, hintFillOnVideo)  },
   { "chipOnVideo",      offsetof(Theme, chipOnVideo)      },
   { "panelOnVideo",     offsetof(Theme, panelOnVideo)     },
   { "progressTrack",    offsetof(Theme, progressTrack)    },
   { "hairline",         offsetof(Theme, hairline)         },
   { "gradientBase",     offsetof(Theme, gradientBase)     },
   { "letterbox",        offsetof(Theme, letterbox)        },
};
#define COLOR_FIELD_COUNT ((int)(sizeof COLOR_FIELDS / sizeof COLOR_FIELDS[0]))

// Says a themes.txt was written for the current palette. A file without it is from an older version and still
// holds that version's [TEE] colours (v1.0 - v2.0: Ember's orange), which would override the new built-in on every
// launch - the new look would simply never appear. initTheme treats such a file the way it treats one from before
// the rebrand: copied to themes.txt.bak, then replaced. The marker is on the header's second line because the
// check only reads the first 4 KB of the file. (V3.0.0: "ember-1" became "ice-1" with the blue palette.)
#define THEMES_FILE_MARKER "palette: gold-1"   // (Test 33) "ice-1" became "gold-1": the [TEE] block is gold now

static const char *THEMES_FILE_HEADER =
   "# TEE Vanced themes - edit over FTP; changes apply on the next launch.\n"
   "# " THEMES_FILE_MARKER " - keep this line: without it the app takes the file for an old one and\n"
   "# replaces it (after copying it to themes.txt.bak).\n"
   "#\n"
   "# Each [Name] block is one theme, and its name is what settings.txt selects with\n"
   "# \"theme=<name>\" (lower case, spaces become hyphens). Colours are #RRGGBB, or #RRGGBBAA\n"
   "# when you want transparency (AA comes last: 00 = clear, FF = solid). Every block inherits\n"
   "# TEE below, so a new one only has to list the colours it changes.\n"
   "\n"
   "# TEE's blue (V3.0.0 - V3.1.1). Settings > Design picks it, or theme=tee-blue.\n"
   "[TEE Blue]\n"
   "appBg=#091117\n"
   "surface=#162A35\n"
   "accent=#38BDF8\n"
   "focusBorder=#38BDF8\n"
   "focusGlow=#38BDF873\n"
   "textPrimary=#F0F7FB\n"
   "textSecondary=#B0C2CF\n"
   "badgeFill=#060B0FD6\n"
   "scrim=#06090DD9\n"
   "rowHighlight=#38BDF833\n"
   "seekTrack=#F0F7FB4D\n"
   "seekNotch=#091117\n"
   "watchedThumbTint=#8C8C8C\n"
   "surface1=#0F1B23\n"
   "surface3=#1F3846\n"
   "textTertiary=#8DA4B3\n"
   "accentSoft=#38BDF833\n"
   "accentText=#7DD3FC\n"
   "onAccent=#04121A\n"
   "live=#E5484D\n"
   "knobGlow=#38BDF880\n"
   "hintFill=#F0F7FB1F\n"
   "hintFillOnVideo=#F0F7FB24\n"
   "chipOnVideo=#0A141AB8\n"
   "panelOnVideo=#0A141ADB\n"
   "progressTrack=#F0F7FB47\n"
   "hairline=#F0F7FB14\n"
   "gradientBase=#05090D\n"
   "letterbox=#000000\n\n"
   "# The palette this app shipped with before the rebrand. Select it with theme=youtube-classic.\n"
   "[YouTube Classic]\n"
   "appBg=#0F0F0F\n"
   "surface=#212121\n"
   "accent=#FF0000\n"
   "focusBorder=#FFFFFF\n"
   "focusGlow=#FFFFFF28\n"
   "textPrimary=#FFFFFF\n"
   "textSecondary=#D0D0D0\n"
   "rowHighlight=#FFFFFF28\n"
   "seekTrack=#FFFFFF66\n"
   "seekNotch=#000000\n"
   "watchedThumbTint=#4D4D4D\n"
   // the v1.0 keys: without them this block would inherit TEE's blue highlights next to its red
   "surface1=#181818\n"
   "surface3=#383838\n"
   "textTertiary=#AAAAAA\n"
   "accentSoft=#FF000033\n"
   "accentText=#FF7A7A\n"
   "onAccent=#FFFFFF\n"
   "live=#FF0000\n"
   "knobGlow=#FF000080\n"
   "hintFill=#FFFFFF1F\n"
   "hintFillOnVideo=#FFFFFF24\n"
   "chipOnVideo=#000000B8\n"
   "panelOnVideo=#000000DB\n"
   "progressTrack=#FFFFFF47\n"
   "hairline=#FFFFFF14\n"
   "gradientBase=#000000\n"
   "letterbox=#000000\n\n";

static Theme         themes[MAX_THEMES];
static ThemeRegistry registry;

const Theme *activeTheme = &themeTee;

#define BLUE_SLUG "tee-blue"   // (Test 33) Settings > Design's blue: the [TEE Blue] block, or themeTeeBlue
static int designBlue;          // the blue is in use

// (Test 33) a theme by its slug: a block of themes.txt, TEE's blue even without its block, else the built-in gold
static void selectThemeSlug(const char *slug)
{
   int themeIndex = slug ? findThemeBySlug(&registry, slug) : -1;
   designBlue = slug && strcmp(slug, BLUE_SLUG) == 0;
   if (themeIndex >= 0)  activeTheme = (const Theme *)getRegisteredTheme(&registry, themeIndex);
   else if (designBlue)  activeTheme = &themeTeeBlue;
   else                  activeTheme = (const Theme *)getRegisteredTheme(&registry, 0);
}

// selects the theme settings.txt names; an absent or unknown name leaves the built-in in place.
static void applySettingsTheme(void)
{
   char text[SETTINGS_BUFFER];
   int length = readFile(settingsPath, text, sizeof text - 1);
   if (length <= 0) return;
   text[length] = '\0';

   const char *slug = findSettingValue(text, "theme");
   if (slug) selectThemeSlug(slug);
}

int isDesignBlue(void) { return designBlue; }

void setDesignBlue(int blue)
{
   const char *slug = blue ? BLUE_SLUG : "tee";
   selectThemeSlug(slug);
   if (saveThemeSetting(slug) != 0) logError("[theme] theme=%s not saved - it applies until the app closes\n", slug);
   else logInfo("[theme] Settings > Design: %s\n", slug);
}

void initTheme(void)
{
   const char *dir = getAppDataDir();
   snprintf(themesPath,   sizeof themesPath,   "%s/themes.txt",     dir);
   snprintf(themesBackup, sizeof themesBackup, "%s/themes.txt.bak", dir);
   snprintf(settingsPath, sizeof settingsPath, "%s/settings.txt",   dir);
   makeDir(dir);

   initThemeRegistry(&registry, themes, sizeof(Theme), &themeTee, "TEE", COLOR_FIELDS, COLOR_FIELD_COUNT);
   activeTheme = (const Theme *)getRegisteredTheme(&registry, 0);   // the guaranteed fallback

   // First launch writes the built-in out in full, so every key is there to edit.
   //
   // A file from before the rebrand is a special case: it has no [TEE] block at all, and its selected
   // theme still names the old palette - so an existing install would keep the old skin for ever and the
   // new one would look like it had failed. A file from before v1.0 is the same problem one step later:
   // it HAS a [TEE] block, but with the old palette in it, and that block overrides the built-in - so the
   // Ember colours would never show. Both are told apart by the missing THEMES_FILE_MARKER alone - a file
   // from before the rebrand predates it as well - so a current file is kept even when the user has deleted
   // its [TEE] block or pushed it past the 4 KB read below; "[TEE]" only names the case in the log. Either
   // file is replaced, but only after it has been copied to themes.txt.bak, so a hand-tuned palette is never
   // simply thrown away.
   char probe[SETTINGS_BUFFER];
   int present  = fileExists(themesPath);
   int existing = present ? readFile(themesPath, probe, sizeof probe - 1) : -1;
   int stale = 0, preRebrand = 0, backedUp = 0;
   if (existing > 0) {
      probe[existing] = '\0';
      preRebrand = strstr(probe, "[TEE]") == NULL;
      stale = strstr(probe, THEMES_FILE_MARKER) == NULL;
      if (stale) {
         // copyFile wants the caller's scratch buffer; probe is free at this point (its contents have
         // already been reduced to the `stale` verdict above).
         backedUp = copyFile(themesPath, themesBackup, probe, sizeof probe) == 0;
         if (backedUp)
            logInfo("[theme] kept the old palette as %s\n", themesBackup);
         else
            logError("[theme] could not back up %s - left it as it is, built-in palette this run\n", themesPath);
      }
   } else if (present && existing < 0) {
      // a file that is there but cannot be read was never checked for the marker - it may be a current one -
      // so it is neither backed up (copyFile would have to read it too) nor overwritten
      logError("[theme] could not read %s - left it as it is\n", themesPath);
   }
   if (!present || existing == 0 || backedUp) {
      const char *reason = !stale ? "first launch" : preRebrand ? "replaced a pre-rebrand file" : "replaced an older palette's file";
      int rc = writeThemeTemplate(&registry, themesPath, THEMES_FILE_HEADER);
      if (rc == 0) logInfo("[theme] wrote %s (%s)\n", themesPath, reason);
      else         logError("[theme] couldn't create %s\n", themesPath);
   }

   // A stale file that could not be backed up is neither replaced nor applied: its old colours would hide the
   // Ember palette, so the built-in applies this run and the next launch tries the backup again. An
   // unreadable file is harmless here - loadThemeFile's own read just fails.
   if (!stale || backedUp) loadThemeFile(&registry, themesPath);
   applySettingsTheme();
}
