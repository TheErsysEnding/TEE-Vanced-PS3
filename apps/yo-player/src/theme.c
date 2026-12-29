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

// YouTube: the web site's dark theme, measured on youtube.com (2026-12-29): #0F0F0F ground, #F1F1F1 titles, #AAAAAA
// channel and view lines, #272727 chips, the #FF0033 progress red and a red LIVE badge. The web has no focus ring;
// a pad needs one, so it is the site's own near-white at 3 px. Secondary text stays at #AAAAAA, which holds at the
// 20 px floor (ui-fonts.h) on a TV.
static const Theme themeYouTube = {
   .appBg            = 0xFF0F0F0F,
   .surface          = 0xFF272727,
   .accent           = 0xFFFF0033,
   .focusBorder      = 0xFFF1F1F1,
   .focusGlow        = 0x26F1F1F1,
   .textPrimary      = 0xFFF1F1F1,
   .textSecondary    = 0xFFAAAAAA,
   .badgeFill        = 0xCC000000,
   .scrim            = 0xD9000000,
   .rowHighlight     = 0x33F1F1F1,
   .seekTrack        = 0x33FFFFFF,
   .seekNotch        = 0xFF0F0F0F,
   .watchedThumbTint = 0xFF8C8C8C,
   .surface1         = 0xFF212121,
   .surface3         = 0xFF3F3F3F,
   .textTertiary     = 0xFFAAAAAA,
   .accentSoft       = 0x33F1F1F1,
   .accentText       = 0xFFFFFFFF,
   .onAccent         = 0xFFFFFFFF,
   .live             = 0xFFCC0000,
   .knobGlow         = 0x80FF0033,
   .hintFill         = 0x1AFFFFFF,
   .hintFillOnVideo  = 0x24FFFFFF,
   .chipOnVideo      = 0xB8000000,
   .panelOnVideo     = 0xE61C1C1C,
   .progressTrack    = 0x47FFFFFF,
   .hairline         = 0x1AFFFFFF,
   .gradientBase     = 0xFF000000,
   .letterbox        = 0xFF000000,
   .focusThickness   = 3,
};

// YouTube TV: the Android TV / youtube.com/tv app, measured 2026-12-29: the same #0F0F0F ground, raised surfaces at
// #373737 (its search pill), and focus as a solid #F1F1F1 plate with a heavier ring. Secondary text is lighter than
// the web's, for the distance. Its block in themes.txt overrides this copy; this one stands in should it be missing.
static const Theme themeYouTubeTv = {
   .appBg            = 0xFF0F0F0F,
   .surface          = 0xFF373737,
   .accent           = 0xFFFF0033,
   .focusBorder      = 0xFFF1F1F1,
   .focusGlow        = 0x40F1F1F1,
   .textPrimary      = 0xFFF1F1F1,
   .textSecondary    = 0xFFC4C4C4,
   .badgeFill        = 0xCC000000,
   .scrim            = 0xD9000000,
   .rowHighlight     = 0x40F1F1F1,
   .seekTrack        = 0x33FFFFFF,
   .seekNotch        = 0xFF0F0F0F,
   .watchedThumbTint = 0xFF8C8C8C,
   .surface1         = 0xFF1F1F1F,
   .surface3         = 0xFF4A4A4A,
   .textTertiary     = 0xFFB0B0B0,
   .accentSoft       = 0x40F1F1F1,
   .accentText       = 0xFFFFFFFF,
   .onAccent         = 0xFFFFFFFF,
   .live             = 0xFFCC0000,
   .knobGlow         = 0x80FF0033,
   .hintFill         = 0x1FFFFFFF,
   .hintFillOnVideo  = 0x24FFFFFF,
   .chipOnVideo      = 0xB8000000,
   .panelOnVideo     = 0xE61C1C1C,
   .progressTrack    = 0x47FFFFFF,
   .hairline         = 0x1FFFFFFF,
   .gradientBase     = 0xFF000000,
   .letterbox        = 0xFF000000,
   .focusThickness   = 5,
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
#define THEMES_FILE_MARKER "palette: youtube-1"   // "gold-1" became "youtube-1": the base block is YouTube's now

static const char *THEMES_FILE_HEADER =
   "# TEE Vanced themes - edit over FTP; changes apply on the next launch.\n"
   "# " THEMES_FILE_MARKER " - keep this line: without it the app takes the file for an old one and\n"
   "# replaces it (after copying it to themes.txt.bak).\n"
   "#\n"
   "# Each [Name] block is one theme, and its name is what settings.txt selects with\n"
   "# \"theme=<name>\" (lower case, spaces become hyphens). Colours are #RRGGBB, or #RRGGBBAA\n"
   "# when you want transparency (AA comes last: 00 = clear, FF = solid). Every block inherits\n"
   "# YouTube below, so a new one only has to list the colours it changes.\n"
   "\n"
   "# YouTube TV (Android TV). Settings > Design picks it, or theme=youtube-tv.\n"
   "[YouTube TV]\n"
   "appBg=#0F0F0F\n"
   "surface=#373737\n"
   "accent=#FF0033\n"
   "focusBorder=#F1F1F1\n"
   "focusGlow=#F1F1F140\n"
   "textPrimary=#F1F1F1\n"
   "textSecondary=#C4C4C4\n"
   "badgeFill=#000000CC\n"
   "scrim=#000000D9\n"
   "rowHighlight=#F1F1F140\n"
   "seekTrack=#FFFFFF33\n"
   "seekNotch=#0F0F0F\n"
   "watchedThumbTint=#8C8C8C\n"
   "surface1=#1F1F1F\n"
   "surface3=#4A4A4A\n"
   "textTertiary=#B0B0B0\n"
   "accentSoft=#F1F1F140\n"
   "accentText=#FFFFFF\n"
   "onAccent=#FFFFFF\n"
   "live=#CC0000\n"
   "knobGlow=#FF003380\n"
   "hintFill=#FFFFFF1F\n"
   "hintFillOnVideo=#FFFFFF24\n"
   "chipOnVideo=#000000B8\n"
   "panelOnVideo=#1C1C1CE6\n"
   "progressTrack=#FFFFFF47\n"
   "hairline=#FFFFFF1F\n"
   "gradientBase=#000000\n"
   "letterbox=#000000\n\n";

static Theme         themes[MAX_THEMES];
static ThemeRegistry registry;

const Theme *activeTheme = &themeYouTube;

#define TV_SLUG "youtube-tv"   // Settings > Design's TV look: the [YouTube TV] block, or themeYouTubeTv
static int designTv;            // the TV design is in use

// a theme by its slug: a block of themes.txt, YouTube TV even without its block, else the built-in YouTube. A slug
// from an older version (tee, tee-blue, youtube-classic) has no block any more and lands on YouTube.
static void selectThemeSlug(const char *slug)
{
   int themeIndex = slug ? findThemeBySlug(&registry, slug) : -1;
   designTv = slug && strcmp(slug, TV_SLUG) == 0;
   if (themeIndex >= 0) activeTheme = (const Theme *)getRegisteredTheme(&registry, themeIndex);
   else if (designTv)   activeTheme = &themeYouTubeTv;
   else                 activeTheme = (const Theme *)getRegisteredTheme(&registry, 0);
}

// selects the theme settings.txt names; an absent or unknown name leaves the built-in in place.
static void applySettingsTheme(void)
{
   char text[SETTINGS_BUFFER];
   int length = readFile(settingsPath, text, sizeof text - 1);
   if (length <= 0) return;
   text[length] = '\0';

   const char *value = findSettingValue(text, "theme");
   if (!value) return;
   // the value runs on to the file's end: only its first word is the slug
   char slug[48];
   int n = 0;
   while (n < (int)sizeof slug - 1 && value[n] && value[n] != '\r' && value[n] != '\n' && value[n] != ' ' &&
          value[n] != '\t' && value[n] != '#') {
      slug[n] = value[n];
      n++;
   }
   slug[n] = 0;
   if (n > 0) selectThemeSlug(slug);
}

int isDesignTv(void) { return designTv; }

void setDesignTv(int tv)
{
   const char *slug = tv ? TV_SLUG : "youtube";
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

   initThemeRegistry(&registry, themes, sizeof(Theme), &themeYouTube, "YouTube", COLOR_FIELDS, COLOR_FIELD_COUNT);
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
