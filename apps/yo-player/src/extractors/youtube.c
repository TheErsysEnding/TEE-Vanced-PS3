// youtube extractor - InnerTube player request + parse.
//
// POSTs the player endpoint as the VISIONOS (Apple Vision Pro) client, which returns
// direct (unciphered) urls and - unlike plain ANDROID/WEB - is not behind the
// GVS PoToken wall, so its adaptive (fragmented) urls above 360p don't 403.
// Those streams are fragmented mp4 (moof); the demuxer handles them.
//
// Fragile by nature: Google keeps closing these token-exempt clients. ANDROID_VR
// (Oculus) was capped to ~60 seconds of media on 2026-08-26; VISIONOS replaced it
// and serves full-length urls. Expect this to need swapping again in future.

#include "extractor.h"
#include "subtitles.h"          // (V3.0.3) isSubtitleLanguageShown: the caption tracks the fonts can draw
#include "app-paths.h"
#include "settings.h"           // getContentRegionCode: the gl of every list request
#include "stream-select.h"      // (V3.1.1 Test 25) isStream4k60Allowed: the bench's 4k60
#include "account.h"            // the signed-in account's lists: its token, and YouTube's TV client they go out as
#include "http.h"               // fetchHttp
#include "string-utilities.h"   // strCopy
#include "dbg.h"                // logInfo (resolve diagnostics)
#include "vfs.h"                // readFile/writeFile/deleteFile (persist the visitor session)
#include "thread.h"             // (V3.0.0) the lock round the channels' pictures
#include "js-engine.h"          // (V4.0.2) runJs: an age-restricted video's stream urls, worked out
#include "i18n.h"               // ... tr: what the play screen says meanwhile
#include <sys/sys_time.h>       // ... sys_time_get_system_time: from when the urls answer

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#define PLAYER_URL "https://www.youtube.com/youtubei/v1/player?prettyPrint=false"
#define SEARCH_URL "https://www.youtube.com/youtubei/v1/search?prettyPrint=false"
#define BROWSE_URL "https://www.youtube.com/youtubei/v1/browse?prettyPrint=false"
#define RESP_CAP   (2 * 1024 * 1024)   // player JSON can pass 1 MB; a truncated response loses formats (and their urls)

// two clients, each for what it does best:
//  - VISIONOS (playback), see below. WEB/plain ANDROID are PoToken-gated for
//    adaptive (their googlevideo urls 403 above 360p - only progressive itag 18
//    is token-exempt); TVHTML5 hit the bot wall; iOS gave only fragmented adaptive.
//  - VISIONOS (Apple Vision Pro) is currently exempt from the GVS PO-token wall and
//    returns direct (un-ciphered) adaptive urls that serve full-length, so it plays
//    above 360p past the ~60s cap that now hits ANDROID_VR (the client it replaced).
//  - WEB (search): search isn't PoToken-gated, and WEB reliably returns the
//    videoRenderer result structure we parse.
#define PLAYER_VERSION "1.02"
#define WEB_VERSION    "2.20250701.00.00"

// visitor session endpoint: mints an anonymous visitorData that clears the
// logged-out LOGIN_REQUIRED ("confirm you're not a bot") wall (see extract()).
// the key below is youtube's own public web key, shipped in every youtube.com page. not a credential.
#define VISITOR_URL "https://www.youtube.com/youtubei/v1/visitor_id?key=AIzaSyAO_FJ2SlqU8Q4STEHLGCilw_Y9_11qcW8&prettyPrint=false"

// the VISIONOS client object, without the wrapping braces so visitorData can
// be appended before the player request closes it. Its gl stays "US" whatever the content region: the player
// answered alike for every gl probed, and this is the one request that decides whether anything plays.
#define PLAYER_CLIENT \
   "\"clientName\":\"VISIONOS\",\"clientVersion\":\"" PLAYER_VERSION "\"," \
   "\"deviceMake\":\"Apple\",\"deviceModel\":\"RealityDevice17,1\"," \
   "\"osName\":\"visionOS\",\"osVersion\":\"26.5.23O471\",\"hl\":\"en\",\"gl\":\"US\""
// The WEB client of every list request: browse, search and their next pages. hl stays "en" - the parsers key on
// English text (" views", " ago", " watching", "Members only"). gl is the content region (settings.h): every
// format built on this takes it as its FIRST argument, and a request reads getContentRegionCode() once and passes
// that one value. The root object is left open for each body's own fields.
#define WEB_CONTEXT_FMT \
   "{\"context\":{\"client\":{\"clientName\":\"WEB\",\"clientVersion\":\"" WEB_VERSION "\",\"hl\":\"en\",\"gl\":\"%s\"}}"

static const char *PLAYER_UA =
   "Mozilla/5.0 (Macintosh; Intel Mac OS X 15_7_3) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.0 Safari/605.1.15";
static const char *WEB_UA =
   "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/125.0.0.0 Safari/537.36";

// player body: the client + the minted visitorData, then the video id. two %s: visitorData, videoId.
static const char *PLAYER_BODY_FMT =
   "{\"context\":{\"client\":{" PLAYER_CLIENT ",\"visitorData\":\"%s\"}},\"videoId\":\"%s\",\"contentCheckOk\":true,\"racyCheckOk\":true}";
// (Test 18) the client asked when VISIONOS says UNPLAYABLE: YouTube plays content "made for kids" - Peppa Pig Deutsch,
// PAW Patrol Deutschland, 24/7 streams the German Live search finds - for no client the app used ("This video is not
// available" for VISIONOS, ANDROID_VR, TV, web and embedded alike), but for IOS, with direct urls that googlevideo
// serves live segments for (X-Head-Seqnum, sq) as it does VISIONOS's (probed 2026-11-12). Asked only then.
#define IOS_VERSION "20.10.4"
static const char *IOS_UA = "com.google.ios.youtube/20.10.4 (iPhone16,2; U; CPU iOS 18_3_2 like Mac OS X;)";
static const char *PLAYER_BODY_IOS_FMT =
   "{\"context\":{\"client\":{\"clientName\":\"IOS\",\"clientVersion\":\"" IOS_VERSION "\",\"deviceMake\":\"Apple\","
   "\"deviceModel\":\"iPhone16,2\",\"osName\":\"iPhone\",\"osVersion\":\"18.3.2.22D82\",\"hl\":\"en\",\"gl\":\"US\","
   "\"visitorData\":\"%s\"}},\"videoId\":\"%s\",\"contentCheckOk\":true,\"racyCheckOk\":true}";
// The visitor-session mint keeps its own fixed client, byte for byte what it always sent: the session it returns
// records the IP's country whatever gl says, and it is minted once and then reused for months.
static const char *VISITOR_BODY =
   "{\"context\":{\"client\":{\"clientName\":\"WEB\",\"clientVersion\":\"" WEB_VERSION "\",\"hl\":\"en\",\"gl\":\"US\"}}}";
// search params combine the "Videos" filter (drops the Shorts shelf, channels and playlists) with a sort
// order. index by SortOrder. canonical values from youtube's own filter menu.
static const char *SEARCH_SORT_PARAMS[SORT_COUNT] = {
   "EgIQAQ==",   // SORT_RELEVANCE (youtube's default)
   "CAMSAhAB",   // SORT_VIEWS (popularity / view count, highest first)
};
// The list bodies are string literals, not const char pointers, so -Wall's format check sees every snprintf
// that uses one: a call that forgets the region is a build warning, not a garbage pointer read at run time. The
// check cannot see the ORDER of the arguments (each is a char *), so every call passes gl straight after the
// format, where a grep for the format name followed by gl can count them.
#define SEARCH_BODY_FMT       WEB_CONTEXT_FMT ",\"query\":\"%s\",\"params\":\"%s\"}"      // gl, escaped query, params
// trending feed. YouTube retired the aggregated Trending page in 2025 (FEtrending now redirects to an empty
// home feed); NewPipe/FreeTube/Invidious replaced it with per-category channel-tab browses that still work
// logged-out. see TRENDING_FEEDS for the ids.
#define TRENDING_BODY_FMT     WEB_CONTEXT_FMT ",\"browseId\":\"%s\",\"params\":\"%s\"}"   // gl, browseId, params
#define CONTINUATION_BODY_FMT WEB_CONTEXT_FMT ",\"continuation\":\"%s\"}"                 // gl, token: any feed's next page

static int hex4(const char *p)
{
   int value = 0;
   for (int i = 0; i < 4; i++) {
      char c = p[i], digit;
      if (c >= '0' && c <= '9') digit = c - '0';
      else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
      else return -1;
      value = value * 16 + digit;
   }
   return value;
}

// copy the json string value of "key" found within [from,end), unescaping the
// usual escapes plus \uXXXX (ascii only - urls and titles are ascii; higher
// code points are dropped). returns 0 if the key was not found, 1 if it was, and 2 if its value did not fit
// `cap` and was cut (readField marks such a text with "...").
static int jsonString(const char *from, const char *end, const char *key, char *out, int cap)
{
   char pat[48];
   int patLen = snprintf(pat, sizeof pat, "\"%s\":\"", key);
   const char *p = from ? strstr(from, pat) : NULL;
   if (!p || p >= end) { if (cap) out[0] = 0; return 0; }
   p += patLen;

   int i = 0;
   while (p < end && *p && *p != '"' && i < cap - 1) {
      if (*p != '\\') { out[i++] = *p++; continue; }
      if (++p >= end) break;                       // consume backslash
      char c = *p++;
      switch (c) {
         case 'n': out[i++] = '\n'; break;
         case 't': out[i++] = '\t'; break;
         case 'r': out[i++] = '\r'; break;
         case 'b': out[i++] = '\b'; break;
         case 'f': out[i++] = '\f'; break;
         case 'u': {
            if (p + 4 > end) { p = end; break; }
            int value = hex4(p);
            p += 4;
            if (value >= 0 && value <= 0x7F) out[i++] = (char)value;   // ascii only
            break;
         }
         default: out[i++] = c; break;              // \/ \\ \" and any other: keep literal
      }
   }
   // The cap cut the value short: never end on half a UTF-8 character. A Cyrillic, Greek or Japanese title is
   // 2-3 bytes a character, and a cut one sends the whole label to FONT_POP with a stray letter at its end.
   // Escapes only ever add ASCII, so they cannot leave a lead byte behind.
   int cut = i == cap - 1 && p < end && *p && *p != '"';
   if (cut && ((unsigned char)*p & 0xC0) == 0x80) {
      while (i > 0 && ((unsigned char)out[i - 1] & 0xC0) == 0x80) i--;   // the cut character's continuation bytes
      if (i > 0 && (unsigned char)out[i - 1] >= 0xC0) i--;               // and its lead byte
   }
   out[i] = 0;
   return cut ? 2 : 1;
}

// A text the viewer reads that its field's size cut short ends in "..." - "The Colin Cowherd Podcast and The Herd
// with Col" read as if the channel were called that. The dots replace the end, at a whole character.
static void markCut(char *out, int cap)
{
   if (cap < 4) return;
   int i = (int)strlen(out);
   if (i > cap - 4) i = cap - 4;                                     // room for "..." and the terminator
   while (i > 0 && ((unsigned char)out[i] & 0xC0) == 0x80) i--;      // never inside a character
   memcpy(out + i, "...", 4);
}

// read the (possibly quoted) integer value of "key" within [from,end). 1 if found.
static int jsonInt(const char *from, const char *end, const char *key, int *out)
{
   char pat[48];
   int patLen = snprintf(pat, sizeof pat, "\"%s\":", key);
   const char *p = from ? strstr(from, pat) : NULL;
   if (!p || p >= end) return 0;
   p += patLen;
   if (*p == '"') p++;      // some numeric fields are quoted (e.g. lengthSeconds)
   *out = atoi(p);
   return 1;
}

static int matches(const char *input)
{
   if (!input) return 0;
   if (strstr(input, "youtu")) return 1;     // youtube.com / youtu.be url
   return (int)strlen(input) == 11;          // bare 11-char video id
}

static int isIdChar(char c)
{
   return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

// copy the 11-char youtube video id from a url (watch?v=, youtu.be/, /shorts/,
// /embed/, /live/) or a bare id into out. returns 1 only if a full 11-char id was found.
static int extractVideoId(const char *input, char *out, int cap)
{
   static const char *markers[] = { "v=", "youtu.be/", "/shorts/", "/embed/", "/live/" };
   const char *id = NULL;
   for (unsigned i = 0; i < sizeof markers / sizeof markers[0]; i++) {
      const char *hit = strstr(input, markers[i]);
      if (hit) { id = hit + strlen(markers[i]); break; }
   }
   if (!id) id = ((int)strlen(input) == 11) ? input : NULL;   // otherwise a bare id
   if (!id) return 0;

   int length = 0;
   while (length < 11 && length < cap - 1 && isIdChar(id[length])) { out[length] = id[length]; length++; }
   out[length] = 0;
   return length == 11;
}

// a bounded strstr: the first needle that starts inside [from, end), or NULL. jsonString/jsonInt run on to the
// end of the response when a key is missing; the audio-track fields below are optional, so each probe stays
// inside its own format object instead of scanning a megabyte for every stream that lacks them.
static int keepChannelAvatar(const char *channelId, const char *from, const char *end);   // (V3.0.0) below

static const char *findIn(const char *from, const char *end, const char *needle)
{
   int length = (int)strlen(needle);
   for (const char *p = from; p + length <= end; p++)
      if (*p == *needle && memcmp(p, needle, length) == 0) return p;
   return NULL;
}

// case-insensitive substring test; word must be given in lower case
static int containsWord(const char *text, const char *word)
{
   int length = (int)strlen(word);
   for (const char *p = text; *p; p++) {
      int i = 0;
      while (i < length && p[i] && toLowerChar(p[i]) == word[i]) i++;
      if (i == length) return 1;
   }
   return 0;
}

// one key of the url's xtags parameter. An audio stream of a video with several tracks carries them as
// "xtags=acont%3Ddubbed-auto%3Alang%3Dde-DE": acont says what the track is (original, dubbed, dubbed-auto,
// descriptive), lang its language. 1 if found.
static int xtagValue(const char *url, const char *key, char *out, int cap)
{
   out[0] = 0;
   const char *x = strstr(url, "xtags=");
   if (!x) return 0;
   x += 6;
   char encoded[192], tags[192];
   int i = 0;
   while (x[i] && x[i] != '&' && i < (int)sizeof encoded - 1) { encoded[i] = x[i]; i++; }
   encoded[i] = 0;
   if (urlDecode(encoded, tags, sizeof tags) < 0) return 0;

   int keyLength = (int)strlen(key);
   for (const char *p = tags; *p; ) {   // "acont=dubbed-auto:lang=de-DE"
      if (strncmp(p, key, keyLength) == 0 && p[keyLength] == '=') {
         p += keyLength + 1;
         for (i = 0; *p && *p != ':' && i < cap - 1; i++) out[i] = *p++;
         out[i] = 0;
         return 1;
      }
      const char *colon = strchr(p, ':');
      if (!colon) break;
      p = colon + 1;
   }
   return 0;
}

// how good one AAC stream of a track is: itag 140 (AAC-LC, 128k) over the others (139 is 48k HE-AAC), and
// YouTube's normal mix over the dynamic-range-compressed copy it serves beside it
static int audioStreamScore(int itag, int isDrc)
{
   return (itag == 140 ? 2 : 0) + (isDrc ? 0 : 1);
}

// An AAC or (V3.0.1) Opus audio stream that belongs to one of several audio tracks goes into out->audioTracks
// rather than out->formats: one entry per track, holding that track's best stream of each codec. Opus was left
// out until V3.0.1, so 1440p (VP9, whose sound is Opus) played whichever track YouTube listed first - an AI dub
// (Arabic first, the original last, on MrBeast's videos) - and Square had no tracks to offer. The track is named by the reply's
// audioTrack object (id, displayName, audioIsDefault) where it has one, and by the url's xtags otherwise -
// whichever the client returns, the same video can be told apart from its dubs. Returns 1 when the stream
// was such a track stream (taken, or dropped as unplayable), 0 for an ordinary single-track audio stream.
static int collectAudioTrack(const char *object, const char *objectEnd, const StreamFormat *format, StreamInfo *out)
{
   char id[24] = "", name[64] = "", acont[24], lang[16];
   int isDefault = 0;
   const char *block = findIn(object, objectEnd, "\"audioTrack\":{");
   if (block) {
      const char *blockEnd = findIn(block, objectEnd, "}");
      if (!blockEnd) blockEnd = objectEnd;
      if (findIn(block, blockEnd, "\"id\":\""))          jsonString(block, blockEnd, "id", id, sizeof id);
      if (findIn(block, blockEnd, "\"displayName\":\"")) jsonString(block, blockEnd, "displayName", name, sizeof name);
      isDefault = findIn(block, blockEnd, "\"audioIsDefault\":true") != NULL;
   }
   xtagValue(format->url, "acont", acont, sizeof acont);
   xtagValue(format->url, "lang", lang, sizeof lang);
   if (!id[0]) {
      if (!lang[0] && !acont[0]) return 0;   // nothing marks it as one of several: an ordinary audio stream
      snprintf(id, sizeof id, "%.11s.%.11s", lang, acont);
   }
   if (!name[0]) snprintf(name, sizeof name, "%s%s%s", lang[0] ? lang : "Audio", acont[0] ? " " : "", acont);

   // displayName is in the request's language (hl=en): "English (United States) original",
   // "German (auto-dubbed)", "English descriptive". acont says the same without depending on hl.
   int rank;
   if (containsWord(name, "descriptive") || strcmp(acont, "descriptive") == 0)    rank = AUDIO_RANK_DESCRIPTIVE;
   else if (containsWord(name, "original") || strcmp(acont, "original") == 0)     rank = AUDIO_RANK_ORIGINAL;
   else if (containsWord(name, "dubbed") || strncmp(acont, "dubbed", 6) == 0)     rank = AUDIO_RANK_DUBBED;
   else if (isDefault)                                                           rank = AUDIO_RANK_DEFAULT;
   else                                                                          rank = AUDIO_RANK_OTHER;

   if (format->needsCipher || !format->url[0]) return 1;   // one of the tracks' streams, but not playable

   AudioTrack *track = NULL;
   for (int i = 0; i < out->audioTrackCount; i++)
      if (strcmp(out->audioTracks[i].id, id) == 0) { track = &out->audioTracks[i]; break; }
   if (!track) {
      if (out->audioTrackCount >= MAX_AUDIO_TRACKS) return 1;
      track = &out->audioTracks[out->audioTrackCount++];
      memset(track, 0, sizeof *track);
      strCopy(track->id, sizeof track->id, id);
      strCopy(track->name, sizeof track->name, name);
      track->rank = rank;
   }
   if (format->isOpus) {   // itag 251 only (parseFormatArray): YouTube's normal mix over its compressed copy
      if (!track->opusItag || (track->opusIsDrc && !format->isDrc)) {
         track->opusItag = format->itag;
         track->opusIsDrc = format->isDrc;
         strCopy(track->opusUrl, sizeof track->opusUrl, format->url);
      }
   } else if (!track->itag || audioStreamScore(format->itag, format->isDrc) > audioStreamScore(track->itag, track->isDrc)) {
      track->itag = format->itag;
      track->isDrc = format->isDrc;
      strCopy(track->url, sizeof track->url, format->url);
   }
   return 1;
}

// one stream of the chosen track, into formats[] as an ordinary audio stream
static void addTrackStream(StreamInfo *out, int itag, int isDrc, int isOpus, const char *url)
{
   if (out->formatCount >= MAX_STREAM_FORMATS) { logError("[yt] no room for the audio stream\n"); return; }
   StreamFormat *format = &out->formats[out->formatCount++];
   memset(format, 0, sizeof *format);
   format->itag = itag;
   format->hasAudio = 1;
   format->isDrc = isDrc;
   format->isOpus = isOpus;
   strCopy(format->container, sizeof format->container, isOpus ? "webm" : "mp4");
   strCopy(format->url, sizeof format->url, url);
}

// Several audio tracks: sort them best first - stable, so equal ranks keep YouTube's order - and put the best
// one's streams into formats[], where pickBestAudio and pickOpusAudio find them as the only audio on offer.
static void finishAudioTracks(StreamInfo *out)
{
   for (int i = 1; i < out->audioTrackCount; i++) {
      if (out->audioTracks[i - 1].rank >= out->audioTracks[i].rank) continue;   // already in place
      AudioTrack moving = out->audioTracks[i];   // ~4 KB of stack; the resolve workers have 64 KB
      int j = i;
      while (j > 0 && out->audioTracks[j - 1].rank < moving.rank) { out->audioTracks[j] = out->audioTracks[j - 1]; j--; }
      out->audioTracks[j] = moving;
   }
   if (out->audioTrackCount == 0) return;

   // the best track's AAC and Opus streams - the first track that has one, should the best lack it
   for (int i = 0; i < out->audioTrackCount; i++) {
      const AudioTrack *track = &out->audioTracks[i];
      if (track->url[0]) { addTrackStream(out, track->itag, track->isDrc, 0, track->url); break; }
   }
   for (int i = 0; i < out->audioTrackCount; i++) {
      const AudioTrack *track = &out->audioTracks[i];
      if (track->opusUrl[0]) { addTrackStream(out, track->opusItag, track->opusIsDrc, 1, track->opusUrl); break; }
   }
}

// parse one formats array (region [arrayStart, regionEnd)) into out->formats.
// progressive entries are muxed (video+audio); adaptive entries are video-only
// or audio-only, classified from the mimeType.
static void parseFormatArray(const char *arrayStart, const char *regionEnd, int progressive, StreamInfo *out)
{
   const char *scan = arrayStart;
   while (out->formatCount < MAX_STREAM_FORMATS) {
      const char *object = strstr(scan, "\"itag\":");
      if (!object || object >= regionEnd) break;
      const char *next = strstr(object + 7, "\"itag\":");
      const char *objectEnd = (next && next < regionEnd) ? next : regionEnd;

      StreamFormat *format = &out->formats[out->formatCount];
      memset(format, 0, sizeof *format);
      jsonInt(object, objectEnd, "itag", &format->itag);
      jsonInt(object, objectEnd, "width", &format->width);
      jsonInt(object, objectEnd, "height", &format->height);
      jsonInt(object, objectEnd, "fps", &format->fps);
      format->needsCipher = !jsonString(object, objectEnd, "url", format->url, sizeof format->url);

      // mimeType is like: video/mp4; codecs="avc1.640028". only mark a stream playable when its codec is
      // one we can actually decode - H.264 (avc1/avc3) video, AAC (mp4a) audio. newer itags carry AV1/VP9
      // video or Opus audio in an mp4/webm container that our demuxer+decoder can't play (itag 787 = AV1),
      // and picking one of those over a real avc1 stream made the video fail to open.
      char mimeType[64] = "";
      jsonString(object, objectEnd, "mimeType", mimeType, sizeof mimeType);
      strCopy(format->container, sizeof format->container, strstr(mimeType, "webm") ? "webm" : "mp4");
      int isAvc = strstr(mimeType, "avc1") != NULL || strstr(mimeType, "avc3") != NULL;
      int isAac = strstr(mimeType, "mp4a") != NULL;
      // (V3.0.0) VP9 in WebM above 1080p, up to 2560 x 1440: YouTube's 1440p (itag 308 at 60 fps, 271 at 30), which
      // the TEE VP9 building block decodes on the SPEs. Profile 0 only - codecs="vp9" or "vp09.00..." - the HDR
      // ones (vp09.02, 10 bit) it refuses. Lower VP9 stays out: H.264 covers it, and every format kept takes an
      // array slot the AAC audio (listed after all the video) needs.
      // (V3.1.0) and 4K at 24 / 25 / 30 fps (itag 313) on TEE VP9 0.3.2 - not 4K60 (315): too heavy for the SPEs.
      // (V3.1.1 Test 25) 4K60 too while the bench's 4k60 asks for it (TEE VP9 0.4.10: Costa Rica 4K60 59.8 a second);
      // (Test 28) always: 4K60 is a part of the app now
      int isVp9 = strstr(mimeType, "webm") && (strstr(mimeType, "\"vp9\"") || strstr(mimeType, "vp09.00.")) &&
                  format->height > 1080 && ((format->height <= 1440 && format->width <= 2560) ||
                                            (format->height <= 2160 && format->width <= 3840 &&
                                             format->fps <= (isStream4k60Allowed() ? 60 : 30)));
      // (Test 14) VP9 1080p - 303 at 60 fps, 248 at 30 - is kept after all, beside 1440p: the stream the player changes
      // to where 1440p is too heavy for the decoder (the VP9 session's measurement: 86 - 97 pictures a second in 1080p)
      int isVp9Low = strstr(mimeType, "webm") && (strstr(mimeType, "\"vp9\"") || strstr(mimeType, "vp09.00.")) &&
                     (format->itag == 303 || format->itag == 248) && format->height <= 1080 && format->width <= 1920;
      if (progressive)                              format->hasVideo = format->hasAudio = 1;
      // (V3.0.0) Opus in WebM, itag 251 only (the best of YouTube's three): VP9's sound, decoded on the PPU
      else if (strncmp(mimeType, "audio/", 6) == 0) {
         int isOpus = strstr(mimeType, "webm") && strstr(mimeType, "opus") && format->itag == 251;
         format->hasAudio = isAac || isOpus;
         format->isOpus = isOpus && !isAac;
      }
      else {
         format->hasVideo = isAvc || isVp9;
         format->isVp9 = isVp9 && !isAvc;
         if (!format->hasVideo && isVp9Low) format->isVp9 = format->vp9Fallback = 1;   // (Test 14) beside, not offered
      }

      // an audio stream of a video with several audio tracks (other languages, AI dubs) is filed by track
      // instead - see collectAudioTrack; the chosen track's streams join formats[] once the array is read.
      // (V3.0.1) Opus too: two dozen dubs' Opus streams used to fill formats[] here, the original's last of all
      int tracked = 0;
      if (format->hasAudio && !format->hasVideo) {
         char drc[4];
         format->isDrc = findIn(object, objectEnd, "\"isDrc\":true") != NULL ||
                         (xtagValue(format->url, "drc", drc, sizeof drc) && drc[0] == '1');
         tracked = collectAudioTrack(object, objectEnd, format, out);
      }

      // keep only formats we can decode (H.264 video, VP9 1440p / AAC audio). dropping AV1/Opus frees array slots
      // so the AAC audio - which youtube lists AFTER all the video formats - isn't pushed past the cap.
      if ((format->hasVideo || format->hasAudio || format->vp9Fallback) && !tracked) out->formatCount++;
      scan = objectEnd;
   }
}

// (V3.0.3) An auto-dubbed video has a speech-recognition track for every dub besides the original's ("a.de" for the
// German dub, "a.en" for the English original): transcripts of a machine's translation, two dozen of them on some
// videos, sorted by name - so the original's could fall past MAX_CAPTION_TRACKS, and a translation was made from the
// first, a dub's. The caption list's audio tracks say which is the original: its id ends in ".4" ("en-US.4"; a dub's
// in ".10"). Its language into `original` ("en"); 1 when the video has other audio tracks besides.
static int findOriginalAudioLanguage(const char *audio, const char *end, char *original, int cap)
{
   int others = 0;
   original[0] = 0;
   for (const char *id = findIn(audio, end, "\"audioTrackId\":\""); id; id = findIn(id + 1, end, "\"audioTrackId\":\"")) {
      const char *value = id + 16;
      const char *quote = findIn(value, end, "\"");
      if (!quote) break;
      int length = (int)(quote - value);
      if (length >= 3 && value[length - 2] == '.' && value[length - 1] == '4') {
         int letters = 0;
         while (letters < length - 2 && letters < cap - 1 && value[letters] != '-' && value[letters] != '.') {
            original[letters] = value[letters];
            letters++;
         }
         original[letters] = 0;
      } else {
         others = 1;
      }
   }
   return others;
}

// whether two language codes name the same language: "en" and "en-US" do
static int sameLanguage(const char *code, const char *language)
{
   size_t length = strlen(language);
   return length > 0 && strncmp(code, language, length) == 0 && (code[length] == 0 || code[length] == '-');
}

// (V3.0.3) the most caption tracks one look at a video takes in - more than any video seen had (26 on a MrBeast
// video); the rest would be left out
#define CAPTION_SCAN_MAX 64

// one caption track's entry in the reply into `track`; 0 when it lacks its url or language
static int copyCaptionTrack(const char *entry, const char *entryEnd, CaptionTrack *track)
{
   if (!jsonString(entry, entryEnd, "baseUrl", track->url, sizeof track->url) ||
       !jsonString(entry, entryEnd, "languageCode", track->languageCode, sizeof track->languageCode))
      return 0;
   if (!jsonString(entry, entryEnd, "text", track->name, sizeof track->name) &&
       !jsonString(entry, entryEnd, "simpleText", track->name, sizeof track->name))
      strCopy(track->name, sizeof track->name, track->languageCode);
   track->translatable  = findIn(entry, entryEnd, "\"isTranslatable\":true") != NULL;
   track->autoGenerated = findIn(entry, entryEnd, "\"kind\":\"asr\"") != NULL;
   return 1;
}

// parse the caption track list into out->captions. the list ends where the renderer's next field
// starts (entries hold nested arrays, so a plain ']' scan would cut early); each entry leads with
// "baseUrl". the display name sits in the entry's name block as "text" (runs) or "simpleText".
// (V3.0.3) YouTube lists the tracks by name, and the first MAX_CAPTION_TRACKS of them used to be kept before the
// player dropped the languages its fonts do not draw: on a video with two dozen languages Arabic, Bangla and two
// Chinese took half the places, and Polish, Russian, Spanish, Portuguese, Turkish and Italian - written by people -
// were never offered. Now every track is looked at first. Those the fonts cannot draw and a dub's transcripts are
// left out, and the places go to the subtitle language's tracks first (getSubtitleLanguage, the region's by
// default), then the original's (the language of the audio track marked ".4", else of the speech recognition),
// then the rest in YouTube's order - in each, a written track before speech recognition.
static void parseCaptionTracks(const char *resp, const char *end, StreamInfo *out)
{
   const char *captions = strstr(resp, "\"captionTracks\"");
   if (!captions) return;
   const char *listEnd = strstr(captions, "\"audioTracks\"");
   if (!listEnd) listEnd = strstr(captions, "\"translationLanguages\"");
   if (!listEnd) listEnd = end;

   // (V3.0.3) a dubbed video's speech-recognition tracks: only the original's is kept
   char original[12] = "";
   int dubbed = 0;
   if (listEnd < end && strncmp(listEnd, "\"audioTracks\"", 13) == 0) {
      const char *audioEnd = strstr(listEnd, "\"translationLanguages\"");
      dubbed = findOriginalAudioLanguage(listEnd, audioEnd ? audioEnd : end, original, sizeof original);
   }

   // every track's place in the reply, its language and whether it is speech recognition
   struct { const char *entry, *entryEnd; char code[12]; int asr, rank; } found[CAPTION_SCAN_MAX];
   int foundCount = 0, total = 0, noFont = 0, transcripts = 0;
   for (const char *scan = captions; ; ) {
      const char *entry = strstr(scan, "\"baseUrl\"");
      if (!entry || entry >= listEnd) break;
      const char *next = strstr(entry + 1, "\"baseUrl\"");
      const char *entryEnd = (next && next < listEnd) ? next : listEnd;
      scan = entryEnd;
      char code[12];
      if (!jsonString(entry, entryEnd, "languageCode", code, sizeof code)) continue;
      total++;
      int asr = findIn(entry, entryEnd, "\"kind\":\"asr\"") != NULL;
      if (!isSubtitleLanguageShown(code)) { noFont++; continue; }
      if (dubbed && original[0] && asr && !sameLanguage(code, original)) { transcripts++; continue; }
      if (foundCount == CAPTION_SCAN_MAX) continue;
      found[foundCount].entry = entry;
      found[foundCount].entryEnd = entryEnd;
      strCopy(found[foundCount].code, sizeof found[foundCount].code, code);
      found[foundCount].asr = asr;
      foundCount++;
   }
   if (!original[0])   // no audio track says which is the original: speech recognition is in the video's language
      for (int i = 0; i < foundCount; i++)
         if (found[i].asr) { strCopy(original, sizeof original, found[i].code); break; }

   const char *want = getSubtitleLanguage();
   for (int i = 0; i < foundCount; i++) {
      int group = (want[0] && sameLanguage(found[i].code, want)) ? 0 : (original[0] && sameLanguage(found[i].code, original)) ? 1 : 2;
      found[i].rank = group * 2 + found[i].asr;
   }
   char order[96] = "";
   for (int rank = 0; rank < 6; rank++)
      for (int i = 0; i < foundCount && out->captionCount < MAX_CAPTION_TRACKS; i++) {
         if (found[i].rank != rank || !copyCaptionTrack(found[i].entry, found[i].entryEnd, &out->captions[out->captionCount]))
            continue;
         out->captionCount++;
         size_t used = strlen(order);
         snprintf(order + used, sizeof order - used, "%s%s%s", used ? " " : "", found[i].code, found[i].asr ? "*" : "");
      }
   if (total)
      logInfo("[yt] %d of %d caption track(s): %s (* speech recognition; left out: %d without a font, %d dub transcript(s))\n",
              out->captionCount, total, order, noFont, transcripts);

   // (V3.0.0, issue #4) YouTube's translation: its list of languages, and the one set for subtitles in it. Each entry is
   // {"languageCode":"cs","languageName":{"runs":[{"text":"Czech"}]}} (or simpleText).
   const char *languages = strstr(captions, "\"translationLanguages\"");
   if (want[0] && languages && out->captionCount > 0) {
      char needle[40];
      snprintf(needle, sizeof needle, "\"languageCode\":\"%s\"", want);
      const char *hit = findIn(languages, end, needle);
      if (hit) {
         const char *following = findIn(hit + 1, end, "\"languageCode\"");
         const char *hitEnd = following ? following : end;
         strCopy(out->translateCode, sizeof out->translateCode, want);
         if (!jsonString(hit, hitEnd, "text", out->translateName, sizeof out->translateName) &&
             !jsonString(hit, hitEnd, "simpleText", out->translateName, sizeof out->translateName))
            strCopy(out->translateName, sizeof out->translateName, want);
         logInfo("[yt] subtitles can be translated into %s (%s)\n", out->translateName, want);
      } else {
         logInfo("[yt] subtitles: no translation into %s offered\n", want);
      }
   }
}

// parse both stream arrays. iOS returns only adaptiveFormats (separate video and
// audio); WEB/TVHTML5 would also carry a progressive "formats" (muxed) array.
static void parseFormats(const char *resp, const char *end, StreamInfo *out)
{
   const char *streaming = strstr(resp, "\"streamingData\"");
   if (!streaming) return;
   const char *progressive = strstr(streaming, "\"formats\"");
   const char *adaptive    = strstr(streaming, "\"adaptiveFormats\"");

   if (progressive)
      parseFormatArray(progressive, (adaptive && adaptive > progressive) ? adaptive : end, 1, out);
   if (adaptive)
      parseFormatArray(adaptive, end, 0, out);
   finishAudioTracks(out);
}

// The anonymous visitor session. Without it a logged-out player request gets LOGIN_REQUIRED. Minting
// a fresh one every launch is itself a bot signal that re-triggers the wall, so it persists to disk:
// we reuse a saved session and only mint (and save) when there's none, or a saved one goes stale.
//
// The file lives in the directory migrateAppData settled on (see app-paths.h). It used to be built from
// YO_DATA_DIR, which pointed it at /dev_hdd0/yo-player even on a console that refuses that folder: there
// nothing was ever saved, and every launch minted a fresh session - the very thing this cache exists to avoid.
static void visitorCachePath(char *out, int cap)
{
   snprintf(out, cap, "%s/visitor.txt", getAppDataDir());
}

static char visitorData[192];
static int  visitorFromDisk;   // the current session was loaded from the cache (vs minted this launch)

static int loadVisitorData(void)
{
   char path[128];
   visitorCachePath(path, sizeof path);
   return readFile(path, visitorData, sizeof visitorData) > 0 && visitorData[0] != 0;
}

static void saveVisitorData(void)
{
   char path[128];
   visitorCachePath(path, sizeof path);
   writeFile(path, visitorData, strlen(visitorData));
}

// a saved session that hit LOGIN_REQUIRED is stale: forget it so the next play mints a fresh one once.
static void dropVisitorData(void)
{
   char path[128];
   visitorCachePath(path, sizeof path);
   deleteFile(path);
   visitorData[0] = 0;
   visitorFromDisk = 0;
}

static int ensureVisitorData(void)
{
   if (visitorData[0]) return 0;
   if (loadVisitorData()) { visitorFromDisk = 1; return 0; }   // reuse the persisted session

   HttpHeader headers[] = {
      { "Content-Type", "application/json" },
      { "User-Agent", WEB_UA },
      { "X-YouTube-Client-Name", "1" },
      { "X-YouTube-Client-Version", WEB_VERSION },
   };
   char *resp = malloc(RESP_CAP);
   if (!resp) return -1;

   int respLen = 0, status = 0;
   int rc = fetchHttp("POST", VISITOR_URL, headers, 4, VISITOR_BODY, (int)strlen(VISITOR_BODY), resp, RESP_CAP, &respLen, &status);
   int ok = (rc == 0 && status == 200 && jsonString(resp, resp + respLen, "visitorData", visitorData, sizeof visitorData));
   free(resp);

   if (!ok) { logError("[yt] visitor_id failed rc=%d status=%d\n", rc, status); return -1; }
   urlDecode(visitorData, visitorData, sizeof visitorData);   // endpoint returns it percent-encoded (%3D)
   visitorFromDisk = 0;
   logInfo("[yt] visitorData minted (%d chars)\n", (int)strlen(visitorData));
   return 0;
}

// XML text nodes escape '&' as "&amp;"; the BaseURL query string needs it back to fetch.
static void unescapeAmp(char *text)
{
   char *write = text;
   for (char *read = text; *read; ) {
      if (strncmp(read, "&amp;", 5) == 0) { *write++ = '&'; read += 5; }
      else *write++ = *read++;
   }
   *write = 0;
}

// copy the first `attr="..."` (or `<tag>...` with close="<") value found at/after text into out; empty if absent.
static void extractBetween(const char *text, const char *open, const char *close, char *out, int cap)
{
   out[0] = 0;
   const char *start = strstr(text, open);
   if (!start) return;
   start += strlen(open);
   const char *stop = strstr(start, close);
   if (!stop) return;
   int length = (int)(stop - start);
   if (length >= cap) length = cap - 1;
   memcpy(out, start, length);
   out[length] = 0;
}

// a live stream's itag urls are a rolling DVR window whose byte-0 init rolls off, so play by DASH segments
// instead: parse the manifest and, for each adaptiveFormat, replace its url with that Representation's
// segment base ("<base>sq/<n>/...") and record the available sq range (window start .. live edge). kind is
// "dashseg" for a live stream and "dashvod" for one that just ended, whose last segment is its end (video-source.c).
static void parseLiveManifest(const char *resp, const char *end, StreamInfo *out, const char *kind)
{
   char manifestUrl[1400];
   if (!jsonString(resp, end, "dashManifestUrl", manifestUrl, sizeof manifestUrl)) return;

   int cap = 4 * 1024 * 1024;   // live DVR manifests enumerate every segment and can pass 1 MB
   char *mpd = (char *)malloc(cap);
   if (!mpd) return;
   HttpHeader headers[] = { { "User-Agent", PLAYER_UA }, { "Accept-Encoding", "identity" } };
   int length = 0, status = 0;
   if (fetchHttp("GET", manifestUrl, headers, 2, NULL, 0, mpd, cap, &length, &status) != 0 || status != 200) {
      logError("[yt] live manifest fetch status=%d len=%d\n", status, length);
      free(mpd);
      return;
   }
   if (length >= cap - 1) logWarn("[yt] live manifest truncated at %d bytes\n", length);

   for (int i = 0; i < out->formatCount; i++) {
      StreamFormat *format = &out->formats[i];
      char idTag[24];
      snprintf(idTag, sizeof idTag, "id=\"%d\"", format->itag);
      const char *rep = strstr(mpd, idTag);
      if (!rep) continue;
      const char *repEnd = strstr(rep, "</Representation>");
      if (!repEnd) repEnd = mpd + length;

      char base[MAX_STREAM_URL];
      extractBetween(rep, "<BaseURL>", "</BaseURL>", base, sizeof base);
      if (!base[0] || strstr(rep, "<BaseURL>") > repEnd) continue;   // this rep has no own BaseURL
      unescapeAmp(base);

      // first + last media="sq/<n>/..." within this representation = the window start and the live edge
      long startSq = -1, edgeSq = -1;
      for (const char *media = rep; (media = strstr(media, "media=\"sq/")) != NULL && media < repEnd; media++) {
         long number = 0;
         for (const char *digit = media + 10; *digit >= '0' && *digit <= '9'; digit++) number = number * 10 + (*digit - '0');
         if (startSq < 0) startSq = number;
         edgeSq = number;
      }
      if (edgeSq < 0) continue;

      format->isLiveSegmented = 1;
      format->liveStartSq = startSq;
      format->liveEdgeSq = edgeSq;
      // the player opens this through the live segment source (see video-source / live-source)
      snprintf(format->url, sizeof format->url, "%s|%ld|%ld|%s", kind, startSq, edgeSq, base);
      logInfo("[yt] live itag %d: sq %ld..%ld baseTail=%s\n", format->itag, startSq, edgeSq,
              (int)strlen(base) > 40 ? base + strlen(base) - 40 : base);
   }
   free(mpd);
}

// The token-exempt clients (VISIONOS, and ANDROID_VR before it) answer live videos WITHOUT a
// dashManifestUrl, so parseLiveManifest has nothing to read and the player would open a rolling
// live url as if it were a static file - a few seconds of video, then "couldn't open stream".
//
// The manifest is not actually needed: googlevideo serves those same urls segment-wise via
// "&sq=<n>" and reports the current live edge in the X-Head-Seqnum response header. Probe the
// first format for that header and build the same dashseg descriptors parseLiveManifest would
// have produced, in the query form ("<url>&sq=") that live-source appends the number to. A stream that just
// ended answers the same way, with its last segment as the head.
static void parseLiveFromSeqnum(StreamInfo *out, const char *kind)
{
   if (out->formatCount <= 0 || !out->formats[0].url[0]) return;

   char seqnum[40] = "";
   // Only the head is wanted: a one-byte buffer reads none of the body. On a stream that had just ended the
   // server sent the head at once and then held the 1-byte body until the connection broke, ~7.6 s later
   // (TEE's console, 2026-11-07, Test11) - and the failed read made the probe throw away the head it had.
   char body[1];
   HttpHeader headers[] = { { "User-Agent", PLAYER_UA }, { "Range", "bytes=0-0" } };
   // findHeader lowercases only the response side, so the name has to be lowercase here
   HttpHeaderCapture capture = { "x-head-seqnum", seqnum, sizeof seqnum };
   int length = 0, status = 0;
   int rc = fetchHttpCapturing("GET", out->formats[0].url, headers, 2, NULL, 0,
                               body, sizeof body, &length, &status, &capture);
   if (rc != 0 && !seqnum[0]) {   // the head is taken before the body is read: it counts whenever it came
      logError("[yt] live seqnum probe failed (status=%d)\n", status);
      return;
   }

   long edgeSq = 0;
   for (const char *digit = seqnum; *digit >= '0' && *digit <= '9'; digit++)
      edgeSq = edgeSq * 10 + (*digit - '0');
   if (edgeSq <= 0) {
      logError("[yt] live probe: no X-Head-Seqnum (status=%d)\n", status);
      return;
   }

   int rewritten = 0;
   for (int i = 0; i < out->formatCount; i++) {
      StreamFormat *format = &out->formats[i];
      if (!format->url[0]) continue;

      char rebuilt[MAX_STREAM_URL];
      // "&sq=" is 4 chars; snprintf truncates rather than overflows, so drop anything that
      // would not survive the round trip instead of handing the player a cut-off url.
      if (snprintf(rebuilt, sizeof rebuilt, "%s|0|%ld|%s&sq=", kind, edgeSq, format->url)
          >= (int)sizeof rebuilt) continue;

      strCopy(format->url, sizeof format->url, rebuilt);
      format->isLiveSegmented = 1;
      format->liveStartSq = 0;
      format->liveEdgeSq = edgeSq;
      rewritten++;
   }
   logInfo("[yt] live via X-Head-Seqnum: edge sq %ld, %d/%d formats\n",
           edgeSq, rewritten, out->formatCount);
}

// (Test 15) the thread whose resolves log quietly (setExtractQuiet)
static volatile sys_ppu_thread_t quietThread;
static volatile int              quietSet;

void setExtractQuiet(int quiet)
{
   sys_ppu_thread_t self;
   sys_ppu_thread_get_id(&self);
   if (quiet) { quietThread = self; __sync_synchronize(); quietSet = 1; }
   else if (quietSet && quietThread == self) quietSet = 0;
}

static int isExtractQuiet(void)
{
   if (!quietSet) return 0;
   sys_ppu_thread_t self;
   sys_ppu_thread_get_id(&self);
   return self == quietThread;
}

static int resolveAgeGated(const char *videoId, StreamInfo *out, int quiet);   // (V4.0.2) below

// (V4.0.2) the anonymous answer to a video YouTube plays only to a signed-in adult: LOGIN_REQUIRED "Sign in to
// confirm your age" (hl=en), or an AGE_ status
static int isAgeGateAnswer(const char *resp, const char *end)
{
   const char *play = strstr(resp, "\"playabilityStatus\"");
   if (!play) return 0;
   char status[32] = "", reason[160] = "";
   jsonString(play, end, "status", status, sizeof status);
   jsonString(play, end, "reason", reason, sizeof reason);
   if (strncmp(status, "AGE_", 4) == 0) return 1;   // AGE_VERIFICATION_REQUIRED, AGE_CHECK_REQUIRED
   return strcmp(status, "LOGIN_REQUIRED") == 0 && containsWord(reason, "your age");
}

static int extractOnce(const char *input, StreamInfo *out)
{
   memset(out, 0, sizeof *out);
   int quiet = isExtractQuiet();

   char videoId[16];
   if (!extractVideoId(input, videoId, sizeof videoId)) return -1;
   if (ensureVisitorData() != 0) return -1;

   char body[1024];
   HttpHeader headers[] = {
      { "Content-Type", "application/json" },
      { "User-Agent", PLAYER_UA },
      { "X-YouTube-Client-Name", "101" },
      { "X-YouTube-Client-Version", PLAYER_VERSION },
      { "X-Goog-Visitor-Id", visitorData },
      { "Origin", "https://www.youtube.com" },
      { "Accept-Encoding", "identity" },
   };

   char *resp = malloc(RESP_CAP);
   if (!resp) return -1;

   int respLen = 0, status = 0;
   const char *end = resp;
   // VISIONOS first; (Test 18) IOS once more when VISIONOS calls the video UNPLAYABLE and gives no streams
   for (int asIos = 0; asIos < 2; asIos++) {
      int bodyLen = snprintf(body, sizeof body, asIos ? PLAYER_BODY_IOS_FMT : PLAYER_BODY_FMT, visitorData, videoId);
      if (asIos) {
         headers[1].value = IOS_UA;
         headers[2].value = "5";
         headers[3].value = IOS_VERSION;
      }
      int rc = fetchHttp("POST", PLAYER_URL, headers, 7, body, bodyLen, resp, RESP_CAP, &respLen, &status);
      if (rc < 0)        { logError("[yt] player POST failed rc=%d\n", rc); free(resp); return rc; }
      if (status != 200) { logError("[yt] player POST status=%d respLen=%d\n", status, respLen); free(resp); return -status; }
      end = resp + respLen;
      if (asIos) break;
      const char *play = strstr(resp, "\"playabilityStatus\"");
      char playStatus[32] = "";
      jsonString(play ? play : resp, end, "status", playStatus, sizeof playStatus);
      if (strcmp(playStatus, "UNPLAYABLE") != 0 || strstr(resp, "\"streamingData\"")) break;
      logInfo("[yt] %s: UNPLAYABLE for VISIONOS (made for kids?) - asking as IOS\n", videoId);
   }

   // (V4.0.2) a video YouTube plays only to a signed-in adult: through its TV client, with the sign-in
   if (!strstr(resp, "\"streamingData\"") && isAgeGateAnswer(resp, end)) {
      free(resp);
      resolveAgeGated(videoId, out, quiet);   // formats, or out->ageGate says why not
      return 0;
   }

   // metadata
   const char *details = strstr(resp, "\"videoDetails\"");
   jsonString(details ? details : resp, end, "title", out->title, sizeof out->title);
   jsonString(details ? details : resp, end, "shortDescription", out->description, sizeof out->description);
   char lenText[16];
   if (jsonString(details ? details : resp, end, "lengthSeconds", lenText, sizeof lenText))
      out->durationSeconds = atoi(lenText);

   parseCaptionTracks(resp, end, out);
   parseFormats(resp, end, out);

   // Diagnostic: the whole ladder this client was offered. stream-select only ever reports the
   // one format it picked, which cannot tell you WHY - e.g. whether a 1080p30 rendition existed
   // at all, or whether the 1080p60 was simply the only 1080p on offer.
   for (int i = 0; i < out->formatCount && !quiet; i++) {
      const StreamFormat *f = &out->formats[i];
      logInfo("[yt] fmt itag=%d %dx%d %dfps %s vid=%d aud=%d cipher=%d url=%d drc=%d\n",
              f->itag, f->width, f->height, f->fps, f->container,
              f->hasVideo, f->hasAudio, f->needsCipher, f->url[0] ? 1 : 0, f->isDrc);
   }
   // and every audio track, best first: the first one is what plays
   for (int i = 0; i < out->audioTrackCount && !quiet; i++) {
      const AudioTrack *t = &out->audioTracks[i];
      logInfo("[yt] audio track %d: %s [%s] rank=%d itag=%d%s opus=%d%s\n", i, t->name, t->id, t->rank, t->itag,
              t->isDrc ? " drc" : "", t->opusItag, t->opusIsDrc ? " drc" : "");
   }

   // a currently-live stream (isLive:true) is a rolling DVR window, so the init/moov at byte 0 may have
   // rolled off - it needs the DASH manifest's explicit init + segment template rather than a static open.
   {
      int liveNow      = strstr(resp, "\"isLive\":true") != NULL;
      // A stream that just ended: for a while YouTube serves its recording only as the live segments, sq 0 to the
      // last one (204 past it), until it has made a video of it - opened as a file it has no moov ("couldn't open
      // stream" on TEE's console, 2026-11-07). It plays like a live stream whose edge stays put and ends there.
      int postLive     = !liveNow && strstr(resp, "\"isPostLiveDvr\":true") != NULL;
      const char *dash = strstr(resp, "\"dashManifestUrl\"");
      out->isLive = liveNow;
      out->isPostLive = postLive;
      if (liveNow || postLive) {
         logInfo("[yt] %s (dash=%d formats=%d dur=%d)\n", liveNow ? "live stream" : "live stream that just ended",
                 dash ? 1 : 0, out->formatCount, out->durationSeconds);
         // the rewind: the streamer's DVR switch, and every adaptive format's segment length and window (the
         // same for all of a stream's formats). Seen 2026-11-07: DVR on for 2 of 6 live streams, 5 s segments
         // (2 s for low latency), a 12 h window; googlevideo still served segments 14 h back with DVR off.
         out->liveDvr = strstr(resp, "\"isLiveDvrEnabled\":true") != NULL;
         const char *streaming = strstr(resp, "\"streamingData\"");
         jsonInt(streaming, end, "targetDurationSec", &out->liveSegmentSec);
         jsonInt(streaming, end, "maxDvrDurationSec", &out->liveWindowSec);
         logInfo("[yt] live rewind %s, %d s segments, window %d s\n", out->liveDvr ? "on" : "off",
                 out->liveSegmentSec, out->liveWindowSec);
         const char *kind = postLive ? "dashvod" : "dashseg";
         parseLiveManifest(resp, end, out, kind);
         int segmented = 0;
         for (int i = 0; i < out->formatCount; i++)
            if (out->formats[i].isLiveSegmented) { segmented = 1; break; }
         // no dashManifestUrl in the reply (every token-exempt client): fall back to the edge probe
         if (!segmented) parseLiveFromSeqnum(out, kind);
      }
   }

   if (out->formatCount == 0) {
      char statusText[32] = "";
      const char *play = strstr(resp, "\"playabilityStatus\"");
      jsonString(play ? play : resp, end, "status", statusText, sizeof statusText);
      logError("[yt] no formats, respLen=%d playability=%s\n", respLen, statusText);
      if (visitorFromDisk && strcmp(statusText, "LOGIN_REQUIRED") == 0) dropVisitorData();   // stale session
   } else {
      if (!quiet) logInfo("[yt] resolved %d formats\n", out->formatCount);
      if (!visitorFromDisk) { saveVisitorData(); visitorFromDisk = 1; }   // persist a session that works
   }

   free(resp);
   return 0;
}

// ---- (V4.0.2) addresses that serve the first minute only ----
//
// Since mid-December 2026 YouTube hands out VISIONOS stream addresses that googlevideo serves only from the start for
// about a minute: the requests after that, and any first one further in, get 403 - videos stopped after 20-45 s
// and autoplay went on to the next (a V4.0.0 user on HEN; RPCS3 the same). Which addresses are capped goes by the
// anonymous visitor session asked with: probed on the PC 2026-12-15, the app's month-old session got capped
// addresses for 6 of 8 videos, a session minted that minute for none (interleaved, the same videos). Minting a new
// session at every start is a bot signal of its own (ensureVisitorData), so it is renewed only when it has worn
// out: right after a resolve, a 1 KB window from the middle of the audio stream tells a capped address (403).

#define CAP_PROBE_MIN_SECONDS 90   // a shorter video fits in the minute a capped address serves anyway
#define CAP_PROBE_TRIES       3    // resolves at the most: the first, then two with a new session

// the number after `key` in a url's query ("clen=" - the resource size), 0 when it is not there
static unsigned long long urlNumber(const char *url, const char *key)
{
   const char *at = strstr(url, key);
   unsigned long long value = 0;
   if (at) for (at += strlen(key); *at >= '0' && *at <= '9'; at++) value = value * 10 + (unsigned long long)(*at - '0');
   return value;
}

// 1 when googlevideo turns down a 1 KB window from the middle of the first audio stream; 0 when it serves it, or
// when there is nothing to ask (no direct audio address, no size in it, no answer)
static int servesFirstMinuteOnly(const StreamInfo *info)
{
   const StreamFormat *probe = NULL;
   for (int i = 0; i < info->formatCount && !probe; i++) {
      const StreamFormat *f = &info->formats[i];
      if (f->hasAudio && !f->hasVideo && !f->needsCipher && !f->isLiveSegmented && strstr(f->url, "googlevideo.com"))
         probe = f;
   }
   unsigned long long size = probe ? urlNumber(probe->url, "clen=") : 0;
   if (size < 64 * 1024) return 0;
   char *url = (char *)malloc(MAX_STREAM_URL + 64);
   char *reply = (char *)malloc(4096);
   int capped = 0;
   if (url && reply) {
      unsigned long long middle = size / 2;
      snprintf(url, MAX_STREAM_URL + 64, "%s&range=%llu-%llu", probe->url, middle, middle + 1023);
      HttpHeader headers[] = { { "User-Agent", WEB_UA } };   // the http stream's own (DEFAULT_UA)
      int length = 0, status = 0;
      int rc = fetchHttp("GET", url, headers, 1, NULL, 0, reply, 4096, &length, &status);
      capped = rc == 0 && status == 403;
      if (rc != 0 || (status != 200 && status != 206 && status != 403))
         logWarn("[yt] the address check got no answer (rc=%d HTTP %d): taken as served\n", rc, status);
   }
   free(url);
   free(reply);
   return capped;
}

static int extract(const char *input, StreamInfo *out)
{
   int quiet = isExtractQuiet();
   for (int attempt = 1; ; attempt++) {
      int rc = extractOnce(input, out);
      // the list view's details never play; a live stream goes by segments, an age-restricted video by the TV
      // client (whose addresses are not capped, and answer nothing before YouTube's ad time)
      if (rc != 0 || quiet || out->formatCount == 0 || out->isLive || out->isPostLive || out->ageGate != AGE_GATE_NONE ||
          out->durationSeconds < CAP_PROBE_MIN_SECONDS || !servesFirstMinuteOnly(out))
         return rc;
      if (attempt >= CAP_PROBE_TRIES) {
         logError("[yt] the addresses still serve the first minute only after %d sessions: played as they are\n", attempt);
         return rc;
      }
      logWarn("[yt] the addresses serve the first minute only - the visitor session has worn out: a new one, asked again\n");
      dropVisitorData();   // the next ensureVisitorData mints a session; extractOnce keeps it once it resolves
   }
}

// copy src into out as a json string body value, escaping " and \ (and dropping
// control chars). the query comes from the on-screen keyboard.
static void jsonEscape(const char *src, char *out, int cap)
{
   int i = 0;
   for (; *src && i < cap - 2; src++) {
      unsigned char c = (unsigned char)*src;
      if (c == '"' || c == '\\') { out[i++] = '\\'; out[i++] = (char)c; }
      else if (c >= 0x20)        { out[i++] = (char)c; }
   }
   out[i] = 0;
}

// pull a nested string from a videoRenderer sub-object: find `container` (e.g. "\"ownerText\""), then read
// `key` (e.g. "text" for a runs array, "simpleText" for a plain value) within the block. Missing = left empty.
static void readField(const char *block, const char *end, const char *container, const char *key, char *out, int cap)
{
   const char *pos = strstr(block, container);
   // every field read here is text on screen (title, channel, duration, date): a cut one says so
   if (pos && pos < end && jsonString(pos, end, key, out, cap) == 2) markCut(out, cap);
}

// the next feed item at or after `from`. search uses "videoRenderer", trending shelves "gridVideoRenderer",
// and channel pages the newer "lockupViewModel"; (V3.1.1 Test 34) a Short is a "shortsLockupViewModel" wherever it
// is (search, shelves, the Shorts page). returns the nearest of them (NULL if none).
static const char *nextItemBlock(const char *from)
{
   static const char *keys[] = { "\"videoRenderer\"", "\"gridVideoRenderer\"", "\"lockupViewModel\"",
                                 "\"shortsLockupViewModel\"" };
   const char *best = NULL;
   for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; i++) {
      const char *hit = strstr(from, keys[i]);
      if (hit && (!best || hit < best)) best = hit;
   }
   return best;
}

static int isDuplicate(const SearchResults *out, const char *videoId)
{
   for (int i = 0; i < out->count; i++) if (strcmp(out->items[i].videoId, videoId) == 0) return 1;
   return 0;
}

// copy the first "content":"..." value within [from,end) whose text ends with `suffix` (e.g. " views",
// " ago"). lockupViewModel metadata rows are plain content strings, not keyed by field.
static void readContentEndingWith(const char *from, const char *end, const char *suffix, char *out, int cap)
{
   int suffixLen = (int)strlen(suffix);
   const char *p = from;
   while ((p = strstr(p, "\"content\":\"")) != NULL && p + 11 <= end) {
      p += 11;                                       // past "content":"
      const char *close = memchr(p, '"', end - p);
      if (!close) break;
      int length = (int)(close - p);
      if (length >= suffixLen && length < cap && strncmp(close - suffixLen, suffix, suffixLen) == 0) {
         memcpy(out, p, length); out[length] = 0; return;
      }
      p = close + 1;
   }
}

// the owning channel's UC id: the first "browseId":"UC..." in the item block (the video owner for a
// videoRenderer, the author for a lockup). left empty if absent.
static void readChannelId(const char *block, const char *end, char *out, int cap)
{
   const char *p = strstr(block, "\"browseId\":\"UC");
   if (p && p < end) jsonString(p, end, "browseId", out, cap);
   else if (cap) out[0] = 0;
}

// One past the closing brace of the JSON object whose '{' is at `open`, or `end` when it does not close before
// it. Strings are skipped whole, escapes included, so a brace inside a title cannot end the object early.
static const char *objectEnd(const char *open, const char *end)
{
   int depth = 0, inString = 0;
   for (const char *p = open; p < end; p++) {
      char c = *p;
      if (inString) {
         if (c == '\\') p++;             // the escaped character, whatever it is
         else if (c == '"') inString = 0;
      }
      else if (c == '"') inString = 1;
      else if (c == '{') depth++;
      else if (c == '}' && --depth == 0) return p + 1;
   }
   return end;
}

// The view count, read only inside the item's own "viewCountText" object. A video gives it as one simpleText
// ("6,100 views"); a live stream gives it as runs ("52,106" + " watching"), which used to leave the field empty
// - or the scan ran on past the field and took a later simpleText such as the overlay's "PREMIERE".
static void readViewCount(const char *block, const char *end, char *out, int cap)
{
   out[0] = 0;
   const char *field = findIn(block, end, "\"viewCountText\":{");   // a null count has no object at all
   if (!field) return;
   const char *fieldEnd = objectEnd(field + 16, end);              // 16 = strlen("\"viewCountText\":")
   if (findIn(field, fieldEnd, "\"simpleText\":\"")) { jsonString(field, fieldEnd, "simpleText", out, cap); return; }

   int length = 0;
   for (const char *run = field; (run = findIn(run, fieldEnd, "\"text\":\"")) != NULL; run += 8) {
      char part[24];
      jsonString(run, fieldEnd, "text", part, sizeof part);
      int partLength = (int)strlen(part), room = cap - 1 - length, cut = partLength > room;
      if (cut) {   // keep what fits, and never half a character
         partLength = room;
         while (partLength > 0 && ((unsigned char)part[partLength] & 0xC0) == 0x80) partLength--;
      }
      memcpy(out + length, part, partLength);
      length += partLength;
      out[length] = 0;
      if (cut) break;
   }
}

// fill one result from a videoRenderer (search) or gridVideoRenderer (trending) block. 1 if it has a title.
static int parseRendererItem(const char *block, const char *end, SearchResult *item)
{
   if (!jsonString(block, end, "videoId", item->videoId, sizeof item->videoId) || !item->videoId[0]) return 0;
   readChannelId(block, end, item->channelId, sizeof item->channelId);
   // (Test 15) the channel's picture, where the item carries one (search, Live): for the cards, the hero and the list
   const char *avatar = findIn(block, end, "\"channelThumbnailSupportedRenderers\":{");
   if (avatar) keepChannelAvatar(item->channelId, avatar, end);
   readField(block, end, "\"title\"", "text", item->title, sizeof item->title);
   if (!item->title[0])   // gridVideoRenderer (trending) uses a plain simpleText title
      readField(block, end, "\"title\"", "simpleText", item->title, sizeof item->title);
   readField(block, end, "\"lengthText\"",        "simpleText", item->duration,  sizeof item->duration);
   // A trending item (gridVideoRenderer) has no lengthText: its duration is only the thumbnail's time overlay, so
   // the Trending cards showed none. It is taken from there when the overlay is a plain duration ("style":
   // "DEFAULT"), never from a LIVE or UPCOMING one, whose text is a word rather than a time.
   if (!item->duration[0]) {
      static const char OVERLAY[] = "\"thumbnailOverlayTimeStatusRenderer\":{";
      const char *overlay = findIn(block, end, OVERLAY);
      if (overlay) {
         const char *open  = overlay + sizeof OVERLAY - 2;   // its '{'
         const char *close = objectEnd(open, end);
         if (findIn(open, close, "\"style\":\"DEFAULT\""))
            jsonString(open, close, "simpleText", item->duration, sizeof item->duration);
      }
   }
   readField(block, end, "\"ownerText\"",         "text",       item->author,    sizeof item->author);
   if (!item->author[0])   // trending items carry the channel in shortBylineText instead
      readField(block, end, "\"shortBylineText\"", "text", item->author, sizeof item->author);
   readViewCount(block, end, item->views, sizeof item->views);
   readField(block, end, "\"publishedTimeText\"", "simpleText", item->published, sizeof item->published);
   // browse surfaces mark a live stream with the time-status overlay, search and the Gaming live tab only with
   // a badge. Bounded to the item: an unbounded search ran on through the rest of the reply for every video.
   item->isLive = findIn(block, end, "\"style\":\"LIVE\"") != NULL ||
                  findIn(block, end, "\"style\":\"BADGE_STYLE_TYPE_LIVE_NOW\"") != NULL;
   return item->title[0] != 0;
}

// fill one result from a lockupViewModel VIDEO block (youtube's newer feed-item format, seen on channel
// pages and other surfaces). 1 if it's a playable video with a title; albums/playlists (other contentTypes) are skipped.
static int parseLockupItem(const char *block, const char *end, SearchResult *item)
{
   const char *videoType = strstr(block, "\"contentType\":\"LOCKUP_CONTENT_TYPE_VIDEO\"");
   if (!videoType || videoType >= end) return 0;
   if (!jsonString(block, end, "contentId", item->videoId, sizeof item->videoId) || !item->videoId[0]) return 0;

   readChannelId(block, end, item->channelId, sizeof item->channelId);
   const char *avatar = findIn(block, end, "\"avatarViewModel\":{");   // (Test 15) its channel's picture
   if (avatar) keepChannelAvatar(item->channelId, avatar, end);
   readField(block, end, "\"lockupMetadataViewModel\"", "content", item->title, sizeof item->title);
   readField(block, end, "\"metadataParts\"",           "content", item->author, sizeof item->author);
   // on a channel's own page the first metadata part is the view count, not the channel name - drop it so
   // the caller can substitute the real channel name (the channel is implied on that page).
   if (strstr(item->author, " views") || strstr(item->author, " watching")) item->author[0] = 0;
   readField(block, end, "\"thumbnailBadgeViewModel\"", "text",    item->duration, sizeof item->duration);
   readContentEndingWith(block, end, " views", item->views, sizeof item->views);
   readContentEndingWith(block, end, " ago",   item->published, sizeof item->published);
   item->isLive = 0;
   return item->title[0] != 0;
}

// (V3.1.1 Test 34) fill one result from a shortsLockupViewModel block: the Short's id from its reel watch endpoint, its
// title and view count from the overlay ("434K views"). A Short names no channel and no length there.
static int parseShortsItem(const char *block, const char *end, SearchResult *item)
{
   const char *watch = findIn(block, end, "\"reelWatchEndpoint\":{");
   if (!watch || !jsonString(watch, end, "videoId", item->videoId, sizeof item->videoId) || !item->videoId[0]) return 0;
   readField(block, end, "\"primaryText\"",   "content", item->title, sizeof item->title);
   readField(block, end, "\"secondaryText\"", "content", item->views, sizeof item->views);
   item->isLive = 0;
   return item->title[0] != 0;
}

// scan a WEB innertube response for feed items (search, trending shelves and channel pages use different
// renderers, dispatched per block) and fill out->items. dedupes by videoId - youtube repeats a
// video across shelves.
static void parseVideoResults(const char *resp, int respLen, SearchResults *out)
{
   const char *end = resp + respLen;
   const char *scan = resp;
   while (out->count < MAX_SEARCH_RESULTS) {
      const char *block = nextItemBlock(scan);
      if (!block) break;
      const char *next = nextItemBlock(block + 1);
      const char *blockEnd = (next && next < end) ? next : end;

      SearchResult *item = &out->items[out->count];
      memset(item, 0, sizeof *item);
      int ok = (strncmp(block + 1, "shortsLockupViewModel", 21) == 0) ? parseShortsItem(block, blockEnd, item)   // (Test 34)
             : (strncmp(block + 1, "lockupViewModel", 15) == 0)
             ? parseLockupItem(block, blockEnd, item)
             : parseRendererItem(block, blockEnd, item);
      // drop members-only videos: they resolve to UNPLAYABLE for an anonymous session (no stream, no author)
      const char *membersBadge = strstr(block, "Members only");
      if (membersBadge && membersBadge < blockEnd) ok = 0;
      if (ok && !isDuplicate(out, item->videoId)) out->count++;
      scan = blockEnd;
   }

   // the "load more" token for the next page. anchor on the OBJECT ("...":{) not the bare name - youtube's
   // response carries a schema list of all renderer names ("...","...") and the bare string matches that
   // first, yielding a garbage token. the real continuationItemRenderer holds continuationCommand > token.
   const char *more = strstr(resp, "\"continuationItemRenderer\":{");
   if (more && more < end) jsonString(more, end, "token", out->continuation, sizeof out->continuation);

   // channel feeds carry the channel's own title in metadata; used to label videos on a channel page that
   // omit their author (the channel is implied). absent in search/trending responses (left empty). anchor on
   // the OBJECT ("...":{) - the bare name appears first in youtube's schema list, and the title after it is a
   // tab ("Home"), not the channel name.
   const char *channelMeta = strstr(resp, "\"channelMetadataRenderer\":{");
   if (channelMeta && channelMeta < end) {
      jsonString(channelMeta, end, "title", out->channelName, sizeof out->channelName);
      // (V3.0.0) and its picture, for the channel's tile on Subscriptions: the renderer's "avatar", by its "externalId"
      char channelId[32];
      const char *metaEnd = objectEnd(channelMeta + sizeof "\"channelMetadataRenderer\":{" - 2, end);
      if (metaEnd && jsonString(channelMeta, metaEnd, "externalId", channelId, sizeof channelId)) {
         const char *avatar = findIn(channelMeta, metaEnd, "\"avatar\":{");
         if (avatar) keepChannelAvatar(channelId, avatar, metaEnd);
      }
   }

   // channel Videos feeds sort by Latest, Popular or Oldest, each with a continuation token the screen re-browses
   // with. YouTube used to send them as three chips (chipViewModel with the text, the token after it); it now sends
   // ONE drop-down chip, "Latest", whose sheet lists the three as listItemViewModel entries, each with its token -
   // so only Latest was found, and Popular and Oldest loaded the plain first page: the Latest list again (seen in
   // RPCS3, Nov 2026; the sheet's tokens answer with their own order, no session needed). The sheet is read first,
   // from the drop-down chip on, and the old chips stay as the fallback. Absent in search/trending (left empty).
   static const char *SORT_CHIP_LABELS[3] = { "Latest", "Popular", "Oldest" };
   const char *sheet = strstr(resp, "\"CHIP_VIEW_MODEL_DISPLAY_TYPE_DROP_DOWN\"");
   for (int chip = 0; chip < 3; chip++) {
      char pat[64];
      const char *found = NULL;
      if (sheet && sheet < end) {
         snprintf(pat, sizeof pat, "\"listItemViewModel\":{\"title\":{\"content\":\"%s\"", SORT_CHIP_LABELS[chip]);
         found = strstr(sheet, pat);
      }
      if (!found || found >= end) {
         snprintf(pat, sizeof pat, "\"chipViewModel\":{\"text\":\"%s\"", SORT_CHIP_LABELS[chip]);
         found = strstr(resp, pat);
      }
      if (found && found < end) jsonString(found, end, "token", out->sortTokens[chip], MAX_SORT_TOKEN);
   }
}

// YouTube names the country it built a page 1 for in its top bar ("countryCode":"DE", near the end of the reply)
// and names none for the United States. A code it does not take gets HTTP 200, an empty page and no country,
// which in the grid looks exactly like an empty list - so the log says which region YouTube really used.
// Continuation replies have no top bar and are not checked. One line whenever the answer changes, not one per
// page. The list workers run one at a time; were two ever to overlap, a log line would repeat or go missing.
static void logRegionEcho(const char *resp, const char *end, const char *sent, int itemCount)
{
   static char loggedSent[4], loggedUsed[8];
   static int  loggedSuspect = -1;

   char named[8] = "";
   const char *badge = strstr(resp, "\"countryCode\":\"");
   if (badge && badge < end) jsonString(badge, end, "countryCode", named, sizeof named);
   int isUs = strcmp(sent, "US") == 0;
   const char *used = named[0] ? named : isUs ? "US" : "none";   // no badge is the normal answer for the US
   int mismatch = named[0] && strcmp(named, sent) != 0;
   int suspect = !named[0] && !isUs && itemCount == 0;

   if (strcmp(loggedSent, sent) == 0 && strcmp(loggedUsed, used) == 0 && loggedSuspect == suspect) return;
   strCopy(loggedSent, sizeof loggedSent, sent);
   strCopy(loggedUsed, sizeof loggedUsed, used);
   loggedSuspect = suspect;
   if (mismatch)     logWarn("[yt] region: sent %s, YouTube used %s\n", sent, used);
   else if (suspect) logWarn("[yt] region: sent %s, YouTube used none and sent no items - it may not take this code\n", sent);
   else              logInfo("[yt] region: sent %s, YouTube used %s\n", sent, used);
}

// a character of a session as YouTube hands it out: base64, url-safe or not
static int isSessionChar(char c)
{
   return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
          c == '-' || c == '_' || c == '+' || c == '/' || c == '=';
}

// A whole session, and nothing else. It goes out again as a header line, so a malformed reply must never be able
// to smuggle a CR or LF into the next request.
static int isSessionToken(const char *text)
{
   int length = 0;
   while (isSessionChar(text[length])) length++;
   return length > 0 && text[length] == 0;
}

// The reply's own session: its first "visitorData", which is responseContext's (it leads every reply), percent-
// decoded as ensureVisitorData does. "" when there is none, or nothing that passes for one whole.
static void captureSession(const char *resp, const char *end, char *out, int cap)
{
   char raw[128];
   out[0] = 0;
   if (!jsonString(resp, end, "visitorData", raw, sizeof raw) || (int)strlen(raw) >= (int)sizeof raw - 1) return;
   // as it comes, percent-encoded ("%3D"): nothing but session characters and '%', so that urlDecode - which stops
   // at a blank, '?' or CR - reads it whole instead of leaving a cut-off start that would pass the check below
   for (const char *c = raw; *c; c++) if (!isSessionChar(*c) && *c != '%') return;
   if (urlDecode(raw, out, cap) < 0 || (int)strlen(out) >= cap - 1 || !isSessionToken(out)) out[0] = 0;
}

// What a WEB list request needs beyond its body. Search, Trending and channel pages use none of it (postAndParse);
// the Live page uses the session parts and the append.
typedef struct {
   const char *pageOneGl;      // the region a page-1 body was built with, checked against the reply (logRegionEcho);
                               // NULL for a continuation, whose reply names no country
   const char *visitorId;      // sent as X-Goog-Visitor-Id when set: a session that passed isSessionToken
   char       *replyVisitor;   // receives the reply's own session (captureSession); NULL = not wanted
   int         replyVisitorCap;
   int         append;         // add the reply's items to out's (deduped by videoId) instead of starting afresh. out
                               // is then left alone unless an answer comes, whose next-page token replaces out's
} WebRequest;

// POST a WEB innertube endpoint with a prebuilt json body, then parse videoRenderers from the response.
static int postAndParseWith(const char *url, const char *body, int bodyLen, const WebRequest *request, SearchResults *out)
{
   if (!request->append) memset(out, 0, sizeof *out);
   if (request->replyVisitor) request->replyVisitor[0] = 0;
   char *resp = malloc(RESP_CAP);
   if (!resp) return -1;

   HttpHeader headers[7] = {   // WEB_UA is a pointer, so these can't be a file-scope const array
      { "Content-Type", "application/json" },
      { "User-Agent", WEB_UA },
      { "X-YouTube-Client-Name", "1" },
      { "X-YouTube-Client-Version", WEB_VERSION },
      { "Origin", "https://www.youtube.com" },
      { "Accept-Encoding", "identity" },
   };
   int headerCount = 6;
   if (request->visitorId && request->visitorId[0]) {   // last, as it was sent when the echo was probed
      headers[6].name = "X-Goog-Visitor-Id";
      headers[6].value = request->visitorId;
      headerCount = 7;
   }

   int respLen = 0, status = 0;
   int rc = fetchHttp("POST", url, headers, headerCount, body, bodyLen, resp, RESP_CAP, &respLen, &status);
   if (rc < 0)        { free(resp); return rc; }
   if (status != 200) { free(resp); return -status; }

   int before = out->count;
   if (request->append) out->continuation[0] = 0;   // the next page is the one this reply names, or none
   parseVideoResults(resp, respLen, out);
   if (request->pageOneGl) logRegionEcho(resp, resp + respLen, request->pageOneGl, out->count - before);
   if (request->replyVisitor) captureSession(resp, resp + respLen, request->replyVisitor, request->replyVisitorCap);
   free(resp);
   return 0;
}

// pageOneGl as in WebRequest.
static int postAndParse(const char *url, const char *body, int bodyLen, const char *pageOneGl, SearchResults *out)
{
   WebRequest request = { pageOneGl, NULL, NULL, 0, 0 };
   return postAndParseWith(url, body, bodyLen, &request, out);
}

// snprintf answers with the length it WOULD have written, and the body is sent bodyLen bytes long: one that did
// not fit is refused rather than sent cut short (or read past its buffer).
static int refuseBody(int bodyLen, SearchResults *out)
{
   logError("[yt] request body of %d bytes does not fit its buffer, not sent\n", bodyLen);
   memset(out, 0, sizeof *out);
   return -1;
}

static int search(const char *query, SortOrder sort, const char *continuation, SearchResults *out)
{
   const char *gl = getContentRegionCode();   // read once: the whole request uses this one value
   char body[MAX_CONTINUATION + 512];
   int bodyLen;
   if (continuation) bodyLen = snprintf(body, sizeof body, CONTINUATION_BODY_FMT, gl, continuation);
   else {
      char escaped[256];
      jsonEscape(query, escaped, sizeof escaped);
      if (sort < 0 || sort >= SORT_COUNT) sort = SORT_RELEVANCE;
      bodyLen = snprintf(body, sizeof body, SEARCH_BODY_FMT, gl, escaped, SEARCH_SORT_PARAMS[sort]);
   }
   if (bodyLen < 0 || bodyLen >= (int)sizeof body) return refuseBody(bodyLen, out);
   return postAndParse(SEARCH_URL, body, bodyLen, continuation ? NULL : gl, out);
}

// (V3.1.1 Test 34) the Shorts page: YouTube's search for #shorts with its own Shorts filter (type 9 - the search's
// "Shorts" choice), the newest and most watched of them in the region; the next pages by the continuation as for search
#define SHORTS_QUERY  "#shorts"
#define SHORTS_PARAMS "EgIQCQ=="
static int fetchShorts(const char *continuation, SearchResults *out)
{
   const char *gl = getContentRegionCode();
   char body[MAX_CONTINUATION + 512];
   int bodyLen;
   if (continuation) bodyLen = snprintf(body, sizeof body, CONTINUATION_BODY_FMT, gl, continuation);
   else bodyLen = snprintf(body, sizeof body, SEARCH_BODY_FMT, gl, SHORTS_QUERY, SHORTS_PARAMS);
   if (bodyLen < 0 || bodyLen >= (int)sizeof body) return refuseBody(bodyLen, out);
   return postAndParse(SEARCH_URL, body, bodyLen, continuation ? NULL : gl, out);
}

// the surviving per-category channel-tab feeds, each a real feed logged-out. order matches TrendingCategory.
static const struct { const char *browseId, *params; } TRENDING_FEEDS[TREND_COUNT] = {
   { "UCOpNcN46UbXVtpKMrmU4Abg", "Egh0cmVuZGluZw%3D%3D" },              // TREND_GAMING
   { "UCEgdi0XIXXZ-qJOFPf4JSKw", "EglzcG9ydHN0YWK4AQCSAwDyBgQKAjIA" },  // TREND_SPORTS
   { "FEpodcasts_destination",   "qgcCCAM%3D" },                        // TREND_PODCASTS
};

// Trending for a language of India (content-focus=): no channel tab lists one language, so it is a search for
// "<language> <topic>", videos only, uploaded this week, most watched first (protobuf 08 03 12 04 08 03 10 01).
// Its next pages are search continuations: they go to the search endpoint too.
#define TRENDING_FOCUS_PARAMS "CAMSBAgDEAE="
static const char *TRENDING_FOCUS_TOPICS[TREND_COUNT] = { "gaming", "sports", "podcast" };

static int fetchTrending(TrendingCategory category, const char *continuation, SearchResults *out)
{
   if (category < 0 || category >= TREND_COUNT) return -1;
   const char *gl, *word;
   getContentFocus(&gl, &word);   // read once: the whole request uses these
   char body[MAX_CONTINUATION + 512];
   int bodyLen;
   if (word) {
      if (continuation) bodyLen = snprintf(body, sizeof body, CONTINUATION_BODY_FMT, gl, continuation);
      else {
         char query[96], escaped[256];
         snprintf(query, sizeof query, "%s %s", word, TRENDING_FOCUS_TOPICS[category]);
         jsonEscape(query, escaped, sizeof escaped);
         bodyLen = snprintf(body, sizeof body, SEARCH_BODY_FMT, gl, escaped, TRENDING_FOCUS_PARAMS);
      }
      if (bodyLen < 0 || bodyLen >= (int)sizeof body) return refuseBody(bodyLen, out);
      return postAndParse(SEARCH_URL, body, bodyLen, continuation ? NULL : gl, out);
   }
   if (continuation) bodyLen = snprintf(body, sizeof body, CONTINUATION_BODY_FMT, gl, continuation);
   else bodyLen = snprintf(body, sizeof body, TRENDING_BODY_FMT, gl, TRENDING_FEEDS[category].browseId, TRENDING_FEEDS[category].params);
   if (bodyLen < 0 || bodyLen >= (int)sizeof body) return refuseBody(bodyLen, out);
   return postAndParse(BROWSE_URL, body, bodyLen, continuation ? NULL : gl, out);
}

// a channel's Videos tab (sorted Latest by default). token NULL = first page via the videos-tab params;
// else a sort-chip or next-page continuation token. the response fills out->sortTokens for the sort chips.
#define CHANNEL_VIDEOS_PARAMS "EgZ2aWRlb3PyBgQKAjoA"
static int getChannel(const char *channelId, const char *token, SearchResults *out)
{
   const char *gl = getContentRegionCode();
   char body[MAX_CONTINUATION + 512];
   int bodyLen;
   if (token) bodyLen = snprintf(body, sizeof body, CONTINUATION_BODY_FMT, gl, token);
   else       bodyLen = snprintf(body, sizeof body, TRENDING_BODY_FMT, gl, channelId, CHANNEL_VIDEOS_PARAMS);
   if (bodyLen < 0 || bodyLen >= (int)sizeof body) return refuseBody(bodyLen, out);
   return postAndParse(BROWSE_URL, body, bodyLen, token ? NULL : gl, out);
}

// ---- the signed-in account's lists (account.h) ----
//
// YouTube answers a request carrying the sign-in only for its TV client (probed in Nov 2026: the WEB client gets
// HTTP 400 with the same token), so these go out as the TV app and come back in its format. Whatever the page
// around them - shelves on the home feed, a grid in the history, a playlist's list - every item is a "tileRenderer",
// a video, a Short, a channel or a playlist by its contentType; the home feed's ad is one with none. Only videos are
// kept, as everywhere in the app. Playback stays anonymous (extract): nothing that plays depends on the sign-in -
// except (V4.0.2) a video YouTube plays only to a signed-in adult (resolveAgeGated, below).

#define TV_CONTEXT_FMT \
   "{\"context\":{\"client\":{\"clientName\":\"TVHTML5\",\"clientVersion\":\"" ACCOUNT_TV_CLIENT_VERSION "\"," \
   "\"hl\":\"en\",\"gl\":\"%s\"}}"
#define TV_BROWSE_BODY_FMT       TV_CONTEXT_FMT ",\"browseId\":\"%s\"}"       // gl, browseId
#define TV_CONTINUATION_BODY_FMT TV_CONTEXT_FMT ",\"continuation\":\"%s\"}"   // gl, token
#define AUTHORIZATION_CAP        3072                                         // "Bearer " and an access token

// in AccountFeed order (extractor.h)
static const char *ACCOUNT_BROWSE_IDS[ACCOUNT_FEED_COUNT] = {
   "FEwhat_to_watch",   // ACCOUNT_FEED_HOME
   "FEsubscriptions",   // ACCOUNT_FEED_SUBSCRIPTIONS
   "FEhistory",         // ACCOUNT_FEED_HISTORY
   "VLWL",              // ACCOUNT_FEED_WATCH_LATER
   "FEchannels",        // ACCOUNT_FEED_CHANNELS
};

// text into a field of its own size; one that does not fit ends in "..." at a whole character
static void copyText(char *out, int cap, const char *text)
{
   int length = (int)strlen(text);
   if (length < cap) { memcpy(out, text, length + 1); return; }
   memcpy(out, text, cap - 1);
   out[cap - 1] = 0;
   markCut(out, cap);
}

static int endsWith(const char *text, const char *suffix)
{
   int length = (int)strlen(text), suffixLength = (int)strlen(suffix);
   return length >= suffixLength && strcmp(text + length - suffixLength, suffix) == 0;
}

// A TV text object's words: its "simpleText", or its "runs" joined. Every probe stays inside [object, end): an
// unbounded search would run on through the rest of a reply that can pass 700 KB, once per field of every tile.
static void readTextObject(const char *object, const char *end, char *out, int cap)
{
   out[0] = 0;
   if (findIn(object, end, "\"simpleText\":\"")) {
      if (jsonString(object, end, "simpleText", out, cap) == 2) markCut(out, cap);
      return;
   }
   int length = 0;
   for (const char *run = object; (run = findIn(run, end, "\"text\":\"")) != NULL; run += 8) {
      char part[160];
      int cut = jsonString(run, end, "text", part, sizeof part) == 2;
      int partLength = (int)strlen(part), room = cap - 1 - length;
      if (partLength > room) {   // keep what fits, and never half a character
         partLength = room;
         cut = 1;
         while (partLength > 0 && ((unsigned char)part[partLength] & 0xC0) == 0x80) partLength--;
      }
      memcpy(out + length, part, partLength);
      length += partLength;
      out[length] = 0;
      if (cut) { markCut(out, cap); break; }
   }
}

// One video tile. Its lines under the title are the channel, then the counts: a badge or two ("4K"), "199K views",
// "•", "3 weeks ago" - just "23 views" in the history, "1.2K watching" for a stream on air. 1 when it has a title.
static int parseTileItem(const char *tile, const char *end, SearchResult *item)
{
   if (!jsonString(tile, end, "contentId", item->videoId, sizeof item->videoId) || strlen(item->videoId) != 11) return 0;
   const char *channel = findIn(tile, end, "\"browseId\":\"UC");   // the long-press menu's "Go to channel"; none on
   if (channel) jsonString(channel, end, "browseId", item->channelId, sizeof item->channelId);   // home tiles

   static const char META[] = "\"tileMetadataRenderer\":{";
   const char *meta = findIn(tile, end, META);
   if (!meta) return 0;
   const char *metaEnd = objectEnd(meta + sizeof META - 2, end);
   static const char TITLE[] = "\"title\":{";
   const char *title = findIn(meta, metaEnd, TITLE);
   if (title) readTextObject(title, objectEnd(title + sizeof TITLE - 2, metaEnd), item->title, sizeof item->title);

   static const char LINE[] = "\"lineRenderer\":{", TEXT[] = "\"text\":{";
   int line = 0;
   for (const char *at = meta; (at = findIn(at, metaEnd, LINE)) != NULL; line++) {
      const char *lineEnd = objectEnd(at + sizeof LINE - 2, metaEnd);
      for (const char *text = at; (text = findIn(text, lineEnd, TEXT)) != NULL; ) {
         const char *textEnd = objectEnd(text + sizeof TEXT - 2, lineEnd);
         char words[96];
         readTextObject(text, textEnd, words, sizeof words);
         if (line == 0) { if (!item->author[0]) copyText(item->author, sizeof item->author, words); }
         else if (endsWith(words, " views") || endsWith(words, " view")) copyText(item->views, sizeof item->views, words);
         else if (endsWith(words, " watching")) { copyText(item->views, sizeof item->views, words); item->isLive = 1; }
         else if (endsWith(words, " ago") || strncmp(words, "Streamed ", 9) == 0)
            copyText(item->published, sizeof item->published, words);
         text = textEnd;
      }
      at = lineEnd;
   }

   // the time on the thumbnail: a plain duration ("style":"DEFAULT"), or LIVE - never UPCOMING's word
   static const char OVERLAY[] = "\"thumbnailOverlayTimeStatusRenderer\":{";
   const char *overlay = findIn(tile, end, OVERLAY);
   if (overlay) {
      const char *open = overlay + sizeof OVERLAY - 2, *close = objectEnd(open, end);
      if (findIn(open, close, "\"style\":\"DEFAULT\"") && findIn(open, close, "\"simpleText\":\""))
         jsonString(open, close, "simpleText", item->duration, sizeof item->duration);
      else if (findIn(open, close, "\"style\":\"LIVE\"")) item->isLive = 1;
   }
   if (item->isLive) item->duration[0] = 0;
   return item->title[0] != 0;
}

// A channel tile (the account's channel list): its id and name, its handle ("@217ae") in author and its subscriber
// count ("4.6M subscribers") in views - the tile's two lines.
// ---- the channels' pictures (V3.0.0) ----
// Subscriptions draws each channel as its picture, every one of them (TEE's choice). YouTube gives it on the account's
// channel list and on a channel's own page; it is kept here by channel id, without its size part
// ("=s88-c-k-c0x00ffffff-no-rj"), so a tile asks for the size it draws. The list workers write, the grid's
// thumbnail workers read: under a lock, created by whichever comes first.
#define AVATAR_SLOTS   512
#define AVATAR_URL_CAP 176
static struct { char id[32]; char url[AVATAR_URL_CAP]; } avatars[AVATAR_SLOTS];
static int avatarCount, avatarNext;
static sys_lwmutex_t avatarLock;
static volatile int avatarLockState;   // 0 none, 1 being created, 2 ready

static void ensureAvatarLock(void)
{
   if (avatarLockState == 2) return;
   if (__sync_bool_compare_and_swap(&avatarLockState, 0, 1)) { createLock(&avatarLock); __sync_synchronize(); avatarLockState = 2; }
   else while (avatarLockState != 2) yieldThread();
}

// the first channel picture in [from, end) - a "url" on one of YouTube's picture hosts - for channelId
static int keepChannelAvatar(const char *channelId, const char *from, const char *end)
{
   if (!channelId || strncmp(channelId, "UC", 2) != 0) return 0;
   static const char KEY[] = "\"url\":\"";
   for (const char *at = from; (at = findIn(at, end, KEY)) != NULL; at += sizeof KEY - 1) {
      const char *u = at + sizeof KEY - 1;
      const char *scheme = "";
      if (strncmp(u, "//yt3.", 6) == 0) scheme = "https:";
      else if (strncmp(u, "https://yt3.", 12) != 0) continue;
      const char *quote = u, *equals = NULL, *slash = NULL;
      while (quote < end && *quote != '"') { if (*quote == '=') equals = quote; if (*quote == '/') slash = quote; quote++; }
      const char *stop = equals && equals > slash ? equals : quote;
      char base[AVATAR_URL_CAP];
      int length = snprintf(base, sizeof base, "%s%.*s", scheme, (int)(stop - u), u);
      if (length <= 0 || length >= (int)sizeof base || memchr(base, '\\', (size_t)length)) return 0;
      ensureAvatarLock();
      lock(&avatarLock);
      int slot = -1;
      for (int i = 0; i < avatarCount && slot < 0; i++) if (strcmp(avatars[i].id, channelId) == 0) slot = i;
      if (slot < 0) {
         if (avatarCount < AVATAR_SLOTS) slot = avatarCount++;
         else { slot = avatarNext; avatarNext = (avatarNext + 1) % AVATAR_SLOTS; }   // full: the oldest goes
         strCopy(avatars[slot].id, sizeof avatars[slot].id, channelId);
      }
      strCopy(avatars[slot].url, sizeof avatars[slot].url, base);
      unlock(&avatarLock);
      return 1;
   }
   return 0;
}

int getChannelAvatarUrl(const char *channelId, int size, char *url, int cap)
{
   if (!channelId || !channelId[0] || avatarLockState != 2) return 0;
   int found = 0;
   lock(&avatarLock);
   for (int i = 0; i < avatarCount && !found; i++)
      if (strcmp(avatars[i].id, channelId) == 0) {
         int length = snprintf(url, cap, "%s=s%d-c-k-c0x00ffffff-no-rj", avatars[i].url, size);   // a JPEG
         found = length > 0 && length < cap;
      }
   unlock(&avatarLock);
   return found;
}

static int parseChannelTile(const char *tile, const char *end, SearchResult *item)
{
   if (!jsonString(tile, end, "contentId", item->channelId, sizeof item->channelId) ||
       strncmp(item->channelId, "UC", 2) != 0) return 0;
   static const char META[] = "\"tileMetadataRenderer\":{", TITLE[] = "\"title\":{";
   static const char LINE[] = "\"lineRenderer\":{", TEXT[] = "\"text\":{";
   const char *meta = findIn(tile, end, META);
   if (!meta) return 1;
   const char *metaEnd = objectEnd(meta + sizeof META - 2, end);
   const char *title = findIn(meta, metaEnd, TITLE);
   if (title) readTextObject(title, objectEnd(title + sizeof TITLE - 2, metaEnd), item->title, sizeof item->title);
   int line = 0;
   for (const char *at = meta; line < 2 && (at = findIn(at, metaEnd, LINE)) != NULL; line++) {
      const char *lineEnd = objectEnd(at + sizeof LINE - 2, metaEnd);
      const char *text = findIn(at, lineEnd, TEXT);
      if (text) {
         char words[96];
         readTextObject(text, objectEnd(text + sizeof TEXT - 2, lineEnd), words, sizeof words);
         if (endsWith(words, " subscribers") || endsWith(words, " subscriber")) copyText(item->views, sizeof item->views, words);
         else if (words[0] == '@') copyText(item->author, sizeof item->author, words);
      }
      at = lineEnd;
   }
   return keepChannelAvatar(item->channelId, tile, end) ? 2 : 1;   // (V3.0.0) 2: with its picture
}

// channels: keep the channel tiles (ACCOUNT_FEED_CHANNELS) instead of the videos
static void parseTileResults(const char *resp, int respLen, int channels, SearchResults *out)
{
   const char *end = resp + respLen;
   int pictures = 0;   // (V3.0.0) channel tiles that came with their picture
   static const char TILE[] = "\"tileRenderer\":{";
   for (const char *at = resp; out->count < MAX_SEARCH_RESULTS && (at = findIn(at, end, TILE)) != NULL; ) {
      const char *open = at + sizeof TILE - 2, *close = objectEnd(open, end);
      at = close;
      if (channels) {
         SearchResult *item = &out->items[out->count];
         memset(item, 0, sizeof *item);
         int got = findIn(open, close, "\"contentType\":\"TILE_CONTENT_TYPE_CHANNEL\"") ? parseChannelTile(open, close, item) : 0;
         if (got) { out->count++; if (got == 2) pictures++; }
         continue;
      }
      if (!findIn(open, close, "\"contentType\":\"TILE_CONTENT_TYPE_VIDEO\"")) continue;   // Shorts, channels, the ad
      if (findIn(open, close, "Members only")) continue;   // unplayable for the anonymous player, as in parseVideoResults
      SearchResult *item = &out->items[out->count];
      memset(item, 0, sizeof *item);
      if (parseTileItem(open, close, item) && !isDuplicate(out, item->videoId)) out->count++;
   }
   // The next page is the reply's LAST nextContinuationData: on the home feed each shelf carries one for its own row
   // and the list of shelves its own after all of them; everywhere else there is just the one.
   static const char NEXT[] = "\"nextContinuationData\":{";
   const char *last = NULL;
   for (const char *at = resp; (at = findIn(at, end, NEXT)) != NULL; at += sizeof NEXT - 1) last = at;
   if (last) jsonString(last, end, "continuation", out->continuation, sizeof out->continuation);
   if (channels) logInfo("[yt] channel tiles: %d of %d with a picture\n", pictures, out->count);
}

// ---- (V4.0.2) the channel picked under Account speaks (account.h) ----
//
// As YouTube's TV app sends it for a channel the Google account manages (a brand account): the Google account's own
// token, and the channel's page id both in the header X-Goog-PageId and in the body as context.user.onBehalfOfUser -
// read from the TV app's script (2026-12-02); SmartTube sends the header, Playlet the body. The Google account itself
// sends neither, and accounts_list is asked without them.

typedef struct {
   char  pageId[ACCOUNT_PAGE_ID_CAP];   // "" = the Google account speaks: header and body as they are
   char *body;                          // the body with the user object put in (malloc'd), or NULL
   int   bodyLength;                    // the length of what is sent
} Speaker;

// who speaks for the signed-in request `body`: the channel picked (speaker->body, freed with dropSpeaker) - or, with
// asGoogleAccount or none picked, the Google account (the body as it is)
static void speakAs(Speaker *speaker, const char *body, int bodyLength, int asGoogleAccount)
{
   static const char CONTEXT[] = "\"context\":{";
   speaker->body = NULL;
   speaker->bodyLength = bodyLength;
   speaker->pageId[0] = 0;
   if (asGoogleAccount) return;
   getAccountChannel(speaker->pageId, sizeof speaker->pageId, NULL, 0);
   const char *at = speaker->pageId[0] ? strstr(body, CONTEXT) : NULL;
   if (!at) { speaker->pageId[0] = 0; return; }
   at += sizeof CONTEXT - 1;
   char user[96];
   int userLength = snprintf(user, sizeof user, "\"user\":{\"onBehalfOfUser\":\"%s\"},", speaker->pageId);
   int head = (int)(at - body);
   char *out = (char *)malloc((size_t)(bodyLength + userLength + 1));
   if (!out) { speaker->pageId[0] = 0; return; }
   memcpy(out, body, (size_t)head);
   memcpy(out + head, user, (size_t)userLength);
   memcpy(out + head + userLength, at, (size_t)(bodyLength - head));
   out[bodyLength + userLength] = 0;
   speaker->body = out;
   speaker->bodyLength = bodyLength + userLength;
}

static void dropSpeaker(Speaker *speaker) { free(speaker->body); speaker->body = NULL; }

// POST a signed-in TV request. The reply's body comes back in a buffer of its own (the caller frees it), NULL on any
// failure. A 401 - the access token refused before its time - is answered once with a fresh one. (V4.0.2) As the
// channel picked under Account, unless asGoogleAccount.
static char *postAccountRawAs(const char *url, const char *body, int bodyLen, const char *what, int cap, int *respLen,
                              int asGoogleAccount)
{
   char *authorization = (char *)malloc(AUTHORIZATION_CAP);
   char *resp = (char *)malloc(cap);
   if (!authorization || !resp) { free(authorization); free(resp); return NULL; }
   Speaker speaker;
   speakAs(&speaker, body, bodyLen, asGoogleAccount);
   int ok = 0;
   for (int attempt = 0; attempt < 2; attempt++) {
      if (getAccountAuthorization(authorization, AUTHORIZATION_CAP) != 0) {
         logWarn("[yt] account %s: not signed in, or the sign-in could not be renewed\n", what);
         break;
      }
      HttpHeader headers[7] = {
         { "Content-Type", "application/json" },
         { "User-Agent", ACCOUNT_TV_USER_AGENT },
         { "X-YouTube-Client-Name", "7" },
         { "X-YouTube-Client-Version", ACCOUNT_TV_CLIENT_VERSION },
         { "Authorization", authorization },
         { "Accept-Encoding", "identity" },
         { "X-Goog-PageId", speaker.pageId },
      };
      int status = 0;
      int rc = fetchHttp("POST", url, headers, speaker.pageId[0] ? 7 : 6, speaker.body ? speaker.body : body,
                         speaker.bodyLength, resp, cap, respLen, &status);
      if (rc < 0) { logError("[yt] account %s: no answer (rc=%d)\n", what, rc); break; }
      if (status == 401 && attempt == 0) { dropAccountAccess(); continue; }
      if (status != 200) { logError("[yt] account %s: HTTP %d\n", what, status); break; }
      ok = 1;
      break;
   }
   memset(authorization, 0, AUTHORIZATION_CAP);
   free(authorization);
   dropSpeaker(&speaker);
   if (!ok) { free(resp); return NULL; }
   return resp;
}

static char *postAccountRaw(const char *url, const char *body, int bodyLen, const char *what, int cap, int *respLen)
{
   return postAccountRawAs(url, body, bodyLen, what, cap, respLen, 0);
}

// ---- (V4.0.2) the identities the sign-in can speak as (account.h) ----

#define ACCOUNTS_LIST_URL  "https://www.youtube.com/youtubei/v1/account/accounts_list?prettyPrint=false"
#define ACCOUNTS_LIST_CAP  (96 * 1024)

// The text of a YouTube text object at `key` inside [from, to): its simpleText, or its first run's text.
static int textOf(const char *from, const char *to, const char *key, char *out, int cap)
{
   out[0] = 0;
   char pattern[48];
   snprintf(pattern, sizeof pattern, "\"%s\":{", key);
   const char *at = findIn(from, to, pattern);
   if (!at) return 0;
   const char *open = at + strlen(pattern) - 1, *close = objectEnd(open, to);
   if (!close) return 0;
   return jsonString(open, close, "simpleText", out, cap) || jsonString(open, close, "text", out, cap);
}

int getAccountIdentities(AccountIdentity *out, int max, int *brandSignIn)
{
   *brandSignIn = 0;
   char body[640];
   int bodyLength = snprintf(body, sizeof body,
      "{\"context\":{\"client\":{\"clientName\":\"TVHTML5\",\"clientVersion\":\"" ACCOUNT_TV_CLIENT_VERSION "\","
      "\"hl\":\"en\",\"gl\":\"US\"}},\"accountReadMask\":{\"returnOwner\":true,\"returnBrandAccounts\":true,"
      "\"returnPersonaAccounts\":false}}");
   int respLength = 0;
   // asked as the sign-in itself: the list is the same whoever speaks, and the TV app asks it so
   char *resp = postAccountRawAs(ACCOUNTS_LIST_URL, body, bodyLength, "identities", ACCOUNTS_LIST_CAP, &respLength, 1);
   if (!resp) return -1;
   const char *end = resp + respLength;
   int count = 0, brandByline = 0, owners = 0;
   static const char ITEM[] = "\"accountItem\":{";
   for (const char *at = resp; count < max && (at = findIn(at, end, ITEM)) != NULL; ) {
      const char *open = at + sizeof ITEM - 2, *close = objectEnd(open, end);
      if (!close) break;
      at = close;
      AccountIdentity *id = &out[count];
      memset(id, 0, sizeof *id);
      textOf(open, close, "accountName", id->name, sizeof id->name);
      textOf(open, close, "channelHandle", id->handle, sizeof id->handle);
      id->hasChannel = findIn(open, close, "\"hasChannel\":true") != NULL;
      const char *page = findIn(open, close, "\"pageIdToken\":{");
      if (page) jsonString(page, close, "pageId", id->pageId, sizeof id->pageId);
      // the byline is the account's e-mail address - read here only for the brand account's own domain, kept nowhere
      char byline[160];
      textOf(open, close, "accountByline", byline, sizeof byline);
      if (strstr(byline, "@pages.plusgoogle.com")) brandByline = 1;
      memset(byline, 0, sizeof byline);
      if (!id->name[0]) strCopy(id->name, sizeof id->name, id->handle);
      if (id->pageId[0]) {
         count++;
      } else if (owners == 0) {   // the signed-in account itself goes first
         AccountIdentity self = *id;
         memmove(&out[1], &out[0], sizeof *out * (size_t)count);
         out[0] = self;
         owners++;
         count++;
      }
   }
   // a brand account signed in by itself: one identity, without a page id, under the brand domain
   *brandSignIn = count == 1 && brandByline;
   logInfo("[account] identities: %d (%d channel%s managed)%s\n", count, count - owners, count - owners == 1 ? "" : "s",
           *brandSignIn ? ", and the sign-in is a channel's own (a brand account)" : "");
   free(resp);
   return count;
}

// ---- (V4.0.2) a video YouTube plays only to a signed-in adult: its TV client, with the sign-in ----
//
// Asked anonymously (extract), such a video is LOGIN_REQUIRED "Sign in to confirm your age". The sign-in above is
// the TV app's, and only the TV clients take it (every other one answers HTTP 400) - and TVHTML5 plays the video
// to an account YouTube knows to be of age. It asks as a Samsung TV (Tizen 2.4: the four device fields and that
// TV's user agent; yt-dlp's tv_samsung): a TV that names no device is handed the "tcl" player script, and the
// request then has to carry that script's eight-digit signatureTimestamp ("The page needs to be reloaded" for any
// other) - probed 2026-12-01, with the same account the PC plays it with.
//
// The TV client's formats come ciphered: every url carries an "n", most a scrambled signature, which only the
// player's own script turns into what googlevideo takes (HTTP 403 otherwise). QuickJS runs it (js-engine.h) with
// yt-dlp's ejs solver (ejs-solver.c): once per player version on the whole script - 49 s and 103 MB on the
// console - which leaves the prepared script on the disk (TV_PLAYER_DIR); then per video on that one: 5 s, 60 MB.
// And googlevideo serves the urls only once the ads YouTube put in front of the video have had their time - its
// 403 until then is what yt-dlp waits out too (available_at): StreamInfo.streamsFromUs.

extern const char   EJS_SOLVER[];
extern const size_t EJS_SOLVER_LENGTH;

#define SAMSUNG_TV_UA \
   "Mozilla/5.0 (SMART-TV; Linux; Tizen 2.4.0) AppleWebKit/538.1 (KHTML, like Gecko) Version/2.4.0 TV Safari/538.1"
#define SAMSUNG_TV_VERSION "5.20260707"
// two %s and a %d: visitorData, videoId, the player script's signatureTimestamp
#define TV_PLAYER_BODY_FMT \
   "{\"context\":{\"client\":{\"clientName\":\"TVHTML5\",\"clientVersion\":\"" SAMSUNG_TV_VERSION "\"," \
   "\"deviceMake\":\"Samsung\",\"deviceModel\":\"UKS9800\",\"osName\":\"Tizen\",\"osVersion\":\"2.4.0\"," \
   "\"userAgent\":\"" SAMSUNG_TV_UA "\",\"hl\":\"en\",\"gl\":\"US\",\"visitorData\":\"%s\"}}," \
   "\"videoId\":\"%s\",\"contentCheckOk\":true,\"racyCheckOk\":true,\"playbackContext\":{\"contentPlaybackContext\":" \
   "{\"html5Preference\":\"HTML5_PREF_WANTS\",\"signatureTimestamp\":%d}}}"

#define TV_PLAYER_DIR      "tv-player"              // in the data folder: <version>.js (prepared), <version>.sts
#define PATH_CAP_TV        192
#define TV_SCRIPT_CAP      (5 * 1024 * 1024)        // the player script as it comes: 2.6 MB (2026-12)
#define TV_PREPARED_CAP    (8 * 1024 * 1024)        // ... prepared: 3.7 MB
#define JS_LIMIT_PREPARE   (120u * 1024 * 1024)     // the console: 103 MB on the whole script (2026-12-01)
#define JS_LIMIT_SOLVE     (80u * 1024 * 1024)      // ... 60 MB on the prepared one
#define MAX_N_CHALLENGES   16                       // one or two per video
#define MAX_SIG_CHALLENGES 64                       // one per ciphered format
#define CHALLENGE_CAP      256                      // n: 17 characters, a signature 100-110
#define AD_WAIT_MAX_MS     (120 * 1000)
#define AD_WAIT_MARGIN_US  (700 * 1000)

// what a long resolve is doing (getResolveNote): written by the resolving thread into the other buffer, then flipped
static char resolveNotes[2][160];
static volatile int resolveNoteAt;
static volatile int resolveStopped;   // stopResolve: QuickJS's stop

static void setResolveNote(const char *text)
{
   int next = !resolveNoteAt;
   strCopy(resolveNotes[next], sizeof resolveNotes[next], text ? text : "");
   __sync_synchronize();
   resolveNoteAt = next;
}

void getResolveNote(char *out, int cap)
{
   if (out && cap > 0) strCopy(out, cap, resolveNotes[resolveNoteAt]);
}

void stopResolve(void) { resolveStopped = 1; }

// one age-restricted resolve at a time: two would each want QuickJS's 100 MB
static sys_lwmutex_t ageLock;
static volatile int ageLockState;   // 0 none, 1 being created, 2 ready

static void ensureAgeLock(void)
{
   if (ageLockState == 2) return;
   if (__sync_bool_compare_and_swap(&ageLockState, 0, 1)) { createLock(&ageLock); __sync_synchronize(); ageLockState = 2; }
   else while (ageLockState != 2) yieldThread();
}

static int isHexDigit(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static int hexValue(char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; }

// the version of the player YouTube's pages load now, from the iframe API (a kilobyte):
// 'https:\/\/www.youtube.com\/s\/player\/7c6eea4a\/www-widgetapi.vflset\/...'
static int currentPlayerVersion(char *version, int cap)
{
   enum { PAGE_CAP = 64 * 1024 };
   char *page = (char *)malloc(PAGE_CAP);
   if (!page) return -1;
   HttpHeader headers[] = { { "User-Agent", WEB_UA }, { "Accept-Encoding", "identity" } };
   int length = 0, status = 0, rc = -1;
   if (fetchHttp("GET", "https://www.youtube.com/iframe_api", headers, 2, NULL, 0, page, PAGE_CAP, &length, &status) == 0 &&
       status == 200) {
      const char *at = strstr(page, "\\/s\\/player\\/");
      int skip = 13;
      if (!at) { at = strstr(page, "/s/player/"); skip = 10; }
      if (at) {
         at += skip;
         int n = 0;
         while (n < 8 && isHexDigit(at[n])) n++;
         if (n == 8 && !isHexDigit(at[8]) && cap > 8) { memcpy(version, at, 8); version[8] = 0; rc = 0; }
      }
   }
   if (rc != 0) logError("[age] the player's version: HTTP %d, %d bytes, none found\n", status, length);
   free(page);
   return rc;
}

static void tvPlayerPath(char *out, int cap, const char *version, const char *ext)
{
   snprintf(out, cap, "%s/" TV_PLAYER_DIR "/%s%s", getAppDataDir(), version, ext);
}

// a whole file, 0-terminated (malloc'd), NULL when it is not there, is empty or is bigger than max
static char *readAll(const char *path, size_t max, size_t *length)
{
   VfsStat info;
   if (statPath(path, &info) != 0 || info.isDir || info.size == 0 || info.size > (uint64_t)max) return NULL;
   char *text = (char *)malloc((size_t)info.size + 1);
   if (!text) return NULL;
   if (readFile(path, text, (int)info.size + 1) < (int)info.size) { free(text); return NULL; }
   text[info.size] = 0;
   if (length) *length = (size_t)info.size;
   return text;
}

// the timestamp in the player script that the request names it by: "signatureTimestamp:20779"
static int signatureTimestampOf(const char *script)
{
   const char *at = strstr(script, "signatureTimestamp:");
   return at ? atoi(at + 19) : 0;
}

// the TV player script of that version: 2.6 MB, malloc'd and 0-terminated
static char *downloadTvPlayer(const char *version, size_t *length)
{
   char url[160];
   snprintf(url, sizeof url, "https://www.youtube.com/s/player/%s/tv-player-ias.vflset/tv-player-ias.js", version);
   char *script = (char *)malloc(TV_SCRIPT_CAP);
   if (!script) return NULL;
   HttpHeader headers[] = { { "User-Agent", WEB_UA }, { "Accept-Encoding", "identity" } };
   int got = 0, status = 0;
   if (fetchHttp("GET", url, headers, 2, NULL, 0, script, TV_SCRIPT_CAP, &got, &status) != 0 || status != 200 ||
       got <= 0 || got >= TV_SCRIPT_CAP - 1) {
      logError("[age] TV player %s: HTTP %d, %d bytes\n", version, status, got);
      free(script);
      return NULL;
   }
   script[got] = 0;
   *length = (size_t)got;
   return script;
}

// the other versions' files go: one prepared player is all the disk keeps
static void dropOtherTvPlayers(const char *version)
{
   char folder[PATH_CAP_TV], name[96], path[PATH_CAP_TV + 96];
   snprintf(folder, sizeof folder, "%s/" TV_PLAYER_DIR, getAppDataDir());
   VfsDir dir;
   if (openDir(folder, &dir) != 0) return;
   VfsEntryType type;
   while (readDir(&dir, name, sizeof name, &type) == 1) {
      if (type != VFS_ENTRY_FILE || strncmp(name, version, strlen(version)) == 0) continue;
      snprintf(path, sizeof path, "%s/%s", folder, name);
      deleteFile(path);
   }
   closeDir(&dir);
}

// ---- the challenges: every url's n, every ciphered format's signature ----

typedef struct {
   int  count;
   char in[MAX_SIG_CHALLENGES][CHALLENGE_CAP];
   char out[MAX_SIG_CHALLENGES][CHALLENGE_CAP];
} ChallengeSet;

typedef struct { ChallengeSet n, sig; } TvChallenges;

static void addChallenge(ChallengeSet *set, int max, const char *text, int length)
{
   if (length <= 0 || length >= CHALLENGE_CAP) return;
   for (int i = 0; i < set->count; i++)
      if ((int)strlen(set->in[i]) == length && memcmp(set->in[i], text, (size_t)length) == 0) return;
   if (set->count >= max) return;
   memcpy(set->in[set->count], text, (size_t)length);
   set->in[set->count][length] = 0;
   set->out[set->count][0] = 0;
   set->count++;
}

static const char *answerOf(const ChallengeSet *set, const char *text, int length)
{
   for (int i = 0; i < set->count; i++)
      if ((int)strlen(set->in[i]) == length && memcmp(set->in[i], text, (size_t)length) == 0)
         return set->out[i][0] ? set->out[i] : NULL;
   return NULL;
}

// the JSON string text [p, q) unescaped (\u0026, \/, \", \\): its length, or -1 when it does not fit cap
static int unescapeJsonText(const char *p, const char *q, char *out, int cap)
{
   int n = 0;
   while (p < q) {
      char c = *p++;
      if (c == '\\' && p < q) {
         char e = *p++;
         if (e == 'u' && q - p >= 4) {
            int value = hex4(p);
            p += 4;
            if (value < 0 || value >= 0x80) return -1;   // a url has none
            c = (char)value;
         } else if (e == 'n') c = '\n';
         else if (e == 't') c = '\t';
         else c = e;
      }
      if (n >= cap - 1) return -1;
      out[n++] = c;
   }
   out[n] = 0;
   return n;
}

// [p, q) percent-decoded ('+' is a space, as a form's query has it): its length, or -1 when it does not fit cap
static int percentDecode(const char *p, const char *q, char *out, int cap)
{
   int n = 0;
   while (p < q) {
      char c = *p++;
      if (c == '%' && q - p >= 2 && isHexDigit(p[0]) && isHexDigit(p[1])) {
         c = (char)(hexValue(p[0]) * 16 + hexValue(p[1]));
         p += 2;
      } else if (c == '+') c = ' ';
      if (n >= cap - 1) return -1;
      out[n++] = c;
   }
   out[n] = 0;
   return n;
}

// `key`'s value in a query (k=v&k=v), percent-decoded: 1, or 0 when it is not there (or does not fit)
static int queryParam(const char *query, const char *key, char *out, int cap)
{
   size_t keyLength = strlen(key);
   for (const char *p = query; p && *p; ) {
      const char *amp = strchr(p, '&');
      const char *partEnd = amp ? amp : p + strlen(p);
      if ((size_t)(partEnd - p) > keyLength && strncmp(p, key, keyLength) == 0 && p[keyLength] == '=')
         return percentDecode(p + keyLength + 1, partEnd, out, cap) >= 0;
      p = amp ? amp + 1 : NULL;
   }
   return 0;
}

// where a url's n parameter's value starts, its length in *length; NULL when it has none
static const char *urlNValue(const char *url, int *length)
{
   for (const char *p = strchr(url, '?'); p; p = strchr(p + 1, '&')) {
      if (p[1] == 'n' && p[2] == '=') {
         const char *value = p + 3, *amp = strchr(value, '&');
         *length = amp ? (int)(amp - value) : (int)strlen(value);
         return value;
      }
   }
   return NULL;
}

// one stream entry of the TV answer: its url, and - a ciphered one - its scrambled signature and the name the
// worked-out one goes under ("sig")
typedef struct {
   char url[MAX_STREAM_URL + 512];
   char s[CHALLENGE_CAP];
   char sp[16];
} TvStream;

// the entry whose value is the JSON string [p, q): a "url", or a "signatureCipher" (s=...&sp=sig&url=...)
static int readTvStream(int ciphered, const char *p, const char *q, TvStream *stream, char *scratch, int scratchCap)
{
   stream->s[0] = 0;
   strCopy(stream->sp, sizeof stream->sp, "signature");
   if (!ciphered) return unescapeJsonText(p, q, stream->url, sizeof stream->url) >= 0 ? 0 : -1;
   if (unescapeJsonText(p, q, scratch, scratchCap) < 0) return -1;
   if (!queryParam(scratch, "url", stream->url, sizeof stream->url) || !queryParam(scratch, "s", stream->s, sizeof stream->s))
      return -1;
   char sp[16];
   if (queryParam(scratch, "sp", sp, sizeof sp) && sp[0]) strCopy(stream->sp, sizeof stream->sp, sp);
   return 0;
}

// The streamingData's stream entries. With out NULL their n values and signatures go into c. Otherwise the answer
// is copied into out with each entry's url worked out - a "signatureCipher" turned into a "url" with the signature,
// every n replaced - and its new length comes back (-1: out is too small). An entry without its answers stays as
// it came: not playable (needsCipher), or googlevideo's 403. (V4.0.2) With bare, a "signatureCipher" without
// its answer becomes its url as it is: for the list view's details, which read the formats and never play them.
static int passTvStreams(const char *resp, const char *end, TvChallenges *c, char *out, int cap, int bare)
{
   enum { SCRATCH_CAP = 8192 };
   const char *streaming = strstr(resp, "\"streamingData\"");
   const char *brace = streaming ? strchr(streaming, '{') : NULL;
   const char *regionEnd = brace ? objectEnd(brace, end) : NULL;
   TvStream *stream = (TvStream *)malloc(sizeof *stream);
   char *scratch = (char *)malloc(SCRATCH_CAP);
   char *url = (char *)malloc(MAX_STREAM_URL + 512);
   int written = 0, failed = !stream || !scratch || !url;
#define EMIT(from, count) do { \
      int count_ = (int)(count); \
      if (out && !failed) { if (written + count_ >= cap) failed = 1; else { memcpy(out + written, (from), (size_t)count_); written += count_; } } \
   } while (0)
   const char *p = resp;
   if (!failed && regionEnd) {
      EMIT(resp, streaming - resp);
      p = streaming;
      while (!failed && p < regionEnd) {
         const char *u = findIn(p, regionEnd, "\"url\":\"");
         const char *s = findIn(p, regionEnd, "\"signatureCipher\":\"");
         const char *at = u && (!s || u < s) ? u : s;
         if (!at) break;
         int ciphered = at == s;
         const char *valueStart = at + (ciphered ? 19 : 7);
         const char *valueEnd = valueStart;
         while (valueEnd < regionEnd && *valueEnd != '"') valueEnd += *valueEnd == '\\' ? 2 : 1;
         if (valueEnd >= regionEnd) break;
         EMIT(p, at - p);
         p = valueEnd + 1;
         if (readTvStream(ciphered, valueStart, valueEnd, stream, scratch, SCRATCH_CAP) != 0 ||
             !strstr(stream->url, "googlevideo.com/videoplayback")) {
            EMIT(at, p - at);
            continue;
         }
         int nLength = 0;
         const char *n = urlNValue(stream->url, &nLength);
         if (!out) {
            if (n) addChallenge(&c->n, MAX_N_CHALLENGES, n, nLength);
            if (ciphered) addChallenge(&c->sig, MAX_SIG_CHALLENGES, stream->s, (int)strlen(stream->s));
            continue;
         }
         const char *nAnswer = n ? answerOf(&c->n, n, nLength) : NULL;
         const char *sigAnswer = ciphered ? answerOf(&c->sig, stream->s, (int)strlen(stream->s)) : NULL;
         int length;
         if (n && nAnswer)
            length = snprintf(url, MAX_STREAM_URL + 512, "%.*s%s%s", (int)(n - stream->url), stream->url, nAnswer, n + nLength);
         else
            length = snprintf(url, MAX_STREAM_URL + 512, "%s", stream->url);
         if (sigAnswer && length > 0 && length < MAX_STREAM_URL + 512)
            length += snprintf(url + length, (size_t)(MAX_STREAM_URL + 512 - length), "&%s=%s", stream->sp, sigAnswer);
         if ((ciphered && !sigAnswer && !bare) || length <= 0 || length >= MAX_STREAM_URL || strchr(url, '"') ||
             strchr(url, '\\')) {
            EMIT(at, p - at);   // left as it was
            continue;
         }
         EMIT("\"url\":\"", 7);
         EMIT(url, length);
         EMIT("\"", 1);
      }
   }
   EMIT(p, end - p);
#undef EMIT
   free(stream);
   free(scratch);
   free(url);
   if (failed) return -1;
   if (out) out[written] = 0;
   return written;
}

// ---- the solver run ----

// the challenge as a JavaScript string: letters, digits and -_=. as they are, anything else \xNN
static void putJsString(char *out, size_t cap, size_t *at, const char *text)
{
   if (*at + 2 >= cap) return;
   out[(*at)++] = '"';
   for (const unsigned char *p = (const unsigned char *)text; *p && *at + 6 < cap; p++) {
      if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' ||
          *p == '=' || *p == '.')
         out[(*at)++] = (char)*p;
      else
         *at += (size_t)snprintf(out + *at, cap - *at, "\\x%02x", *p);
   }
   out[(*at)++] = '"';
}

static void putText(char *out, size_t cap, size_t *at, const char *text)
{
   size_t length = strlen(text);
   if (*at + length >= cap) return;
   memcpy(out + *at, text, length);
   *at += length;
}

// ejs's solver and, after it, the call: on the whole player script (`prepare`) or on the prepared one, __input.
// Its answer: "n <challenge> <answer>" / "sig <challenge> <answer>" lines ("error <kind> <text>" for one that
// failed), a "--" line, then the prepared script (only when it was made).
static char *buildSolverScript(int prepare, const TvChallenges *c, size_t *length)
{
   size_t cap = EJS_SOLVER_LENGTH + 4096 + (size_t)(c->n.count + c->sig.count) * (CHALLENGE_CAP * 4 + 4);
   char *script = (char *)malloc(cap);
   if (!script) return NULL;
   memcpy(script, EJS_SOLVER, EJS_SOLVER_LENGTH);
   size_t at = EJS_SOLVER_LENGTH;
   putText(script, cap, &at, "\n;(function () {\n var requests = [{ type: \"n\", challenges: [");
   for (int i = 0; i < c->n.count; i++) { if (i) putText(script, cap, &at, ","); putJsString(script, cap, &at, c->n.in[i]); }
   putText(script, cap, &at, "] }, { type: \"sig\", challenges: [");
   for (int i = 0; i < c->sig.count; i++) { if (i) putText(script, cap, &at, ","); putJsString(script, cap, &at, c->sig.in[i]); }
   putText(script, cap, &at, "] }];\n var r = jsc({ type: \"");
   putText(script, cap, &at, prepare ? "player" : "preprocessed");
   putText(script, cap, &at,
           "\", player: __input, preprocessed_player: __input, requests: requests, output_preprocessed: true });\n"
           " var text = \"\";\n"
           " for (var i = 0; i < r.responses.length; i++) {\n"
           "  var res = r.responses[i], kind = requests[i].type;\n"
           "  if (res.type !== \"result\") { text += \"error \" + kind + \" \" + String(res.error).split(\"\\n\")[0] + \"\\n\"; continue; }\n"
           "  for (var k in res.data) text += kind + \" \" + k + \" \" + res.data[k] + \"\\n\";\n"
           " }\n"
           " return text + \"--\\n\" + (r.preprocessed_player || \"\");\n"
           "})()\n");
   if (at >= cap) { free(script); return NULL; }
   script[at] = 0;
   *length = at;
   return script;
}

// the run's answer into c; *prepared at the prepared script after the "--" line (empty without one). The count of
// answers comes back.
static int readSolverAnswer(char *answer, TvChallenges *c, char **prepared)
{
   int solved = 0;
   *prepared = NULL;
   for (char *p = answer; p && *p; ) {
      char *eol = strchr(p, '\n');
      if (eol) *eol = 0;
      if (strcmp(p, "--") == 0) { *prepared = eol ? eol + 1 : p + 2; break; }
      ChallengeSet *set = strncmp(p, "n ", 2) == 0 ? &c->n : strncmp(p, "sig ", 4) == 0 ? &c->sig : NULL;
      if (set) {
         char *in = strchr(p, ' ') + 1, *gap = strchr(in, ' ');
         if (gap) {
            *gap = 0;
            for (int i = 0; i < set->count; i++)
               if (strcmp(set->in[i], in) == 0 && strlen(gap + 1) < CHALLENGE_CAP) {
                  strCopy(set->out[i], CHALLENGE_CAP, gap + 1);
                  solved++;
               }
         }
      } else if (strncmp(p, "error ", 6) == 0) {
         logError("[age] solver: %.200s\n", p + 6);
      }
      p = eol ? eol + 1 : NULL;
   }
   return solved;
}

// ---- the ads in front of the video ----

static const char *lastBefore(const char *from, const char *limit, const char *needle)
{
   const char *last = NULL;
   for (const char *q = findIn(from, limit, needle); q; q = findIn(q + 1, limit, needle)) last = q;
   return last;
}

// how long the ads YouTube put in front of the video take, in ms: what googlevideo waits for before it serves the
// urls. As yt-dlp reads it (_get_available_at_timestamp): each instreamVideoAdRenderer of a placement at the start
// (AD_PLACEMENT_KIND_START) or of a slot before the content (SLOT_TRIGGER_EVENT_BEFORE_CONTENT) - its skip offset
// when it may be skipped, else its length (playerVars' length_seconds).
static int preRollAdMs(const char *resp, const char *end)
{
   static const char RENDERER[] = "\"instreamVideoAdRenderer\"";
   int total = 0;
   for (const char *p = findIn(resp, end, RENDERER); p; ) {
      const char *next = findIn(p + 1, end, RENDERER);
      const char *kind = lastBefore(resp, p, "\"AD_PLACEMENT_KIND_");
      const char *slot = lastBefore(resp, p, "\"SLOT_TRIGGER_EVENT_");
      const char *mark = kind > slot ? kind : slot;
      int before = mark && (strncmp(mark, "\"AD_PLACEMENT_KIND_START\"", 25) == 0 ||
                            strncmp(mark, "\"SLOT_TRIGGER_EVENT_BEFORE_CONTENT\"", 35) == 0);
      if (before) {
         const char *rendererEnd = next ? next : end;
         const char *skip = findIn(p, rendererEnd, "\"skipOffsetMilliseconds\":");
         const char *seconds = findIn(p, rendererEnd, "length_seconds=");
         int ms = skip ? atoi(skip + 25) : seconds ? atoi(seconds + 15) * 1000 : 0;
         if (ms > 0) total += ms;
      }
      p = next;
   }
   return total > AD_WAIT_MAX_MS ? AD_WAIT_MAX_MS : total;
}

// ---- the resolve ----

// the player request as the Samsung TV, with the sign-in - (V4.0.2) as the channel picked under Account, unless
// asGoogleAccount: 0 with the answer in resp, or -1
static int postTvPlayer(const char *videoId, int sts, char *resp, int cap, int *respLength, int asGoogleAccount)
{
   if (ensureVisitorData() != 0) return -1;
   char body[1400];
   int bodyLength = snprintf(body, sizeof body, TV_PLAYER_BODY_FMT, visitorData, videoId, sts);
   if (bodyLength <= 0 || bodyLength >= (int)sizeof body) return -1;
   char *authorization = (char *)malloc(AUTHORIZATION_CAP);
   if (!authorization) return -1;
   Speaker speaker;
   speakAs(&speaker, body, bodyLength, asGoogleAccount);
   int rc = -1;
   for (int attempt = 0; attempt < 2 && rc != 0; attempt++) {
      if (getAccountAuthorization(authorization, AUTHORIZATION_CAP) != 0) {
         logWarn("[age] the sign-in could not be renewed\n");
         break;
      }
      HttpHeader headers[] = {
         { "Content-Type", "application/json" },
         { "User-Agent", SAMSUNG_TV_UA },
         { "X-YouTube-Client-Name", "7" },
         { "X-YouTube-Client-Version", SAMSUNG_TV_VERSION },
         { "X-Goog-Visitor-Id", visitorData },
         { "Origin", "https://www.youtube.com" },
         { "Accept-Encoding", "identity" },
         { "Authorization", authorization },
         { "X-Goog-PageId", speaker.pageId },
      };
      int status = 0;
      if (fetchHttp("POST", PLAYER_URL, headers, speaker.pageId[0] ? 9 : 8, speaker.body ? speaker.body : body,
                    speaker.bodyLength, resp, cap, respLength, &status) != 0) {
         logError("[age] TV player request: no answer\n");
         break;
      }
      if (status == 401 && attempt == 0) { dropAccountAccess(); continue; }   // the token went stale before its time
      if (status != 200) { logError("[age] TV player request: HTTP %d\n", status); break; }
      rc = 0;
   }
   memset(authorization, 0, AUTHORIZATION_CAP);
   free(authorization);
   dropSpeaker(&speaker);
   return rc;
}

// the version whose prepared player the disk has (dropOtherTvPlayers keeps one): 0, or -1 when there is none
static int findPreparedVersion(char *version, int cap)
{
   char folder[PATH_CAP_TV], name[96];
   snprintf(folder, sizeof folder, "%s/" TV_PLAYER_DIR, getAppDataDir());
   VfsDir dir;
   if (openDir(folder, &dir) != 0) return -1;
   VfsEntryType type;
   int rc = -1;
   while (rc != 0 && readDir(&dir, name, sizeof name, &type) == 1) {
      int n = 0;
      while (n < 8 && isHexDigit(name[n])) n++;
      if (type == VFS_ENTRY_FILE && n == 8 && strcmp(name + 8, ".sts") == 0 && cap > 8) {
         memcpy(version, name, 8);
         version[8] = 0;
         rc = 0;
      }
   }
   closeDir(&dir);
   return rc;
}

// One go with the player script of `version`. YouTube takes the timestamps of several versions at a time - two
// player requests a minute apart named e7620c75 and b485e332 (2026-12-01) - so the prepared one serves until
// YouTube calls it too old: then *stale, and its files are gone.
// (V4.0.2) The list view's details want a version's signatureTimestamp but not its script prepared: the script is
// downloaded for it once a session (the prepared one's .sts serves when there is one). 0 when it cannot be had.
static int detailsTimestampOf(const char *version)
{
   static char knownVersion[16];
   static int  knownSts;
   if (knownSts > 0 && strcmp(knownVersion, version) == 0) return knownSts;
   size_t length = 0;
   char *script = downloadTvPlayer(version, &length);
   int sts = script ? signatureTimestampOf(script) : 0;
   free(script);
   if (sts > 0) { strCopy(knownVersion, sizeof knownVersion, version); knownSts = sts; }
   return sts;
}

static int tryTvResolve(const char *videoId, const char *version, StreamInfo *out, int quiet, int *stale)
{
   *stale = 0;
   char stsPath[PATH_CAP_TV], scriptPath[PATH_CAP_TV];
   tvPlayerPath(stsPath, sizeof stsPath, version, ".sts");
   tvPlayerPath(scriptPath, sizeof scriptPath, version, ".js");
   // quiet: the list view's details (video-details.c, the only quiet resolve). They read the formats' qualities and
   // never play them, so no player script is run for them - 5 s and 60 MB a video on the console, and the screen
   // would wait for it when a video is opened meanwhile (stopVideoDetails) - and none is prepared
   int detailsOnly = quiet;

   // the player script: prepared before (the disk), or the whole one to prepare now
   size_t scriptLength = 0;
   char stsText[16] = "";
   int sts = readFile(stsPath, stsText, sizeof stsText) > 0 ? atoi(stsText) : 0;
   char *script = NULL;
   int prepare = 0;
   if (detailsOnly) {
      if (sts <= 0) sts = detailsTimestampOf(version);
      if (sts <= 0) { logError("[age] TV player %s: no signatureTimestamp for the details\n", version); return -1; }
   } else {
      script = sts > 0 ? readAll(scriptPath, TV_PREPARED_CAP, &scriptLength) : NULL;
      prepare = script == NULL;
      if (prepare) {
         setResolveNote(tr("Loading YouTube's TV player..."));
         script = downloadTvPlayer(version, &scriptLength);
         if (!script) return -1;
         sts = signatureTimestampOf(script);
         if (sts <= 0) { logError("[age] TV player %s: no signatureTimestamp\n", version); free(script); return -1; }
      }
   }
   logInfo("[age] %s: TV player %s, signatureTimestamp %d, %s (%u KB)\n", videoId, version, sts,
           detailsOnly ? "for the details only" : prepare ? "to prepare" : "prepared", (unsigned)(scriptLength >> 10));

   char *resp = (char *)malloc(RESP_CAP);
   int respLength = 0, rc = -1;
   if (!resp) { free(script); return -1; }
   char pageId[ACCOUNT_PAGE_ID_CAP];
   getAccountChannel(pageId, sizeof pageId, NULL, 0);
   uint64_t answeredUs = 0;
   const char *end = resp;
   // as the channel picked under Account first (YouTube then asks the Google account behind it); should that still
   // want "your primary account", once more as the Google account itself
   for (int asGoogleAccount = 0; ; asGoogleAccount++) {
      if (postTvPlayer(videoId, sts, resp, RESP_CAP, &respLength, asGoogleAccount) != 0) { free(resp); free(script); return -1; }
      answeredUs = sys_time_get_system_time();
      end = resp + respLength;
      char playStatus[32] = "", reason[256] = "";
      const char *play = strstr(resp, "\"playabilityStatus\"");
      jsonString(play ? play : resp, end, "status", playStatus, sizeof playStatus);
      jsonString(play ? play : resp, end, "reason", reason, sizeof reason);
      if (strcmp(playStatus, "OK") == 0 && strstr(resp, "\"streamingData\"")) break;
      logError("[age] %s: the TV client with the sign-in%s: %s (%s)\n", videoId,
               pageId[0] ? (asGoogleAccount ? ", as the Google account" : ", as the channel picked") : "",
               playStatus[0] ? playStatus : "-", reason[0] ? reason : "-");
      if (pageId[0] && !asGoogleAccount && strstr(reason, "primary account")) continue;
      // "The page needs to be reloaded": the timestamp - the prepared script is no good any more
      if (strstr(reason, "reloaded")) { deleteFile(scriptPath); deleteFile(stsPath); *stale = !prepare; }
      // UNPLAYABLE "... Sign in to your primary account to confirm your age.": the sign-in is a channel's, a brand
      // account - which has no birthday (a tester's, 2026-12-02; pytubefix #108, SmartTube #1299)
      else if (strstr(reason, "primary account")) out->ageGate = AGE_GATE_CHANNEL;
      else out->ageGate = AGE_GATE_REFUSED;
      free(resp);
      free(script);
      return -1;
   }

   // the challenges, worked out by the player script in QuickJS
   TvChallenges *c = (TvChallenges *)calloc(1, sizeof *c);
   char *code = NULL, *answer = NULL, *rewritten = NULL;
   size_t codeLength = 0;
   if (!c) goto done;
   if (!detailsOnly) {
      passTvStreams(resp, end, c, NULL, 0, 0);
      if (c->n.count == 0 && c->sig.count == 0) { logError("[age] %s: no stream to work out\n", videoId); goto done; }
      code = buildSolverScript(prepare, c, &codeLength);
      if (!code) goto done;
      setResolveNote(prepare ? tr("Preparing YouTube's TV player - once, about a minute...")
                             : tr("Unlocking the age-restricted video..."));
      resolveStopped = 0;
      JsRunInfo info;
      if (runJs(code, codeLength, script, scriptLength, prepare ? JS_LIMIT_PREPARE : JS_LIMIT_SOLVE, &resolveStopped,
                &answer, &info) != 0) {
         logError("[age] %s: the solver failed after %u ms (heap up to %u KB): %s\n", videoId, info.ms,
                  (unsigned)(info.peakBytes >> 10), info.error);
         // a prepared script that throws is prepared anew next time - not one the memory ran out for
         if (!prepare && !resolveStopped && !strstr(info.error, "memory")) { deleteFile(scriptPath); deleteFile(stsPath); }
         goto done;
      }
      char *prepared = NULL;
      int solved = readSolverAnswer(answer, c, &prepared);
      logInfo("[age] %s: %d of %d challenges in %u ms, heap up to %u KB\n", videoId, solved, c->n.count + c->sig.count,
              info.ms, (unsigned)(info.peakBytes >> 10));
      if (prepare && prepared && prepared[0]) {
         char folder[PATH_CAP_TV];
         snprintf(folder, sizeof folder, "%s/" TV_PLAYER_DIR, getAppDataDir());
         makeDir(folder);
         dropOtherTvPlayers(version);
         snprintf(stsText, sizeof stsText, "%d", sts);
         if (writeFile(scriptPath, prepared, (uint64_t)strlen(prepared)) == 0 && writeFile(stsPath, stsText, strlen(stsText)) == 0)
            logInfo("[age] TV player %s prepared: %u KB on the disk\n", version, (unsigned)(strlen(prepared) >> 10));
      }
      if (solved == 0) goto done;
   }

   // the answer with every url worked out (for the details: every url as it came), then read as any player answer
   int rewrittenCap = respLength + (c->sig.count + 8) * 512 + 1024;
   rewritten = (char *)malloc((size_t)rewrittenCap);
   int rewrittenLength = rewritten ? passTvStreams(resp, end, c, rewritten, rewrittenCap, detailsOnly) : -1;
   if (rewrittenLength <= 0) { logError("[age] %s: the answer could not be rewritten\n", videoId); goto done; }
   const char *rEnd = rewritten + rewrittenLength;
   const char *details = strstr(rewritten, "\"videoDetails\"");
   jsonString(details ? details : rewritten, rEnd, "title", out->title, sizeof out->title);
   jsonString(details ? details : rewritten, rEnd, "shortDescription", out->description, sizeof out->description);
   char lengthText[16];
   if (jsonString(details ? details : rewritten, rEnd, "lengthSeconds", lengthText, sizeof lengthText))
      out->durationSeconds = atoi(lengthText);
   parseCaptionTracks(rewritten, rEnd, out);
   parseFormats(rewritten, rEnd, out);
   int playable = 0;
   for (int i = 0; i < out->formatCount; i++) {
      const StreamFormat *f = &out->formats[i];
      if (!f->needsCipher && f->url[0]) playable++;
      if (!quiet)
         logInfo("[age] fmt itag=%d %dx%d %dfps %s vid=%d aud=%d cipher=%d\n", f->itag, f->width, f->height, f->fps,
                 f->container, f->hasVideo, f->hasAudio, f->needsCipher);
   }
   int adMs = preRollAdMs(resp, end);
   out->streamsFromUs = adMs > 0 ? answeredUs + (uint64_t)adMs * 1000 + AD_WAIT_MARGIN_US : 0;
   logInfo("[age] %s: %d formats, %d playable; YouTube's ads before it: %d ms\n", videoId, out->formatCount, playable, adMs);
   if (playable > 0) { out->ageGate = AGE_GATE_OPEN; rc = 0; }

done:
   free(rewritten);
   free(answer);
   free(code);
   free(c);
   free(resp);
   free(script);
   return rc;
}

static int resolveAgeGatedLocked(const char *videoId, StreamInfo *out, int quiet)
{
   if (!isAccountSignedIn()) {
      logInfo("[age] %s is age-restricted, and no account is signed in\n", videoId);
      out->ageGate = AGE_GATE_SIGN_IN;
      return -1;
   }
   out->ageGate = AGE_GATE_SCRIPT;   // until it is through
   // the prepared player on the disk first (no 50 s of preparing, no version to ask for); the current one when
   // there is none, or when YouTube calls the prepared one too old
   char version[16];
   int fromDisk = findPreparedVersion(version, sizeof version) == 0;
   if (!fromDisk && currentPlayerVersion(version, sizeof version) != 0) return -1;
   int stale = 0;
   int rc = tryTvResolve(videoId, version, out, quiet, &stale);
   if (rc != 0 && stale && !resolveStopped) {
      logInfo("[age] the prepared player %s is too old for YouTube now - preparing the current one\n", version);
      out->ageGate = AGE_GATE_SCRIPT;
      if (currentPlayerVersion(version, sizeof version) == 0) rc = tryTvResolve(videoId, version, out, quiet, &stale);
   }
   return rc;
}

static int resolveAgeGated(const char *videoId, StreamInfo *out, int quiet)
{
   ensureAgeLock();
   lock(&ageLock);
   int rc = resolveAgeGatedLocked(videoId, out, quiet);
   if (!quiet) setResolveNote("");   // under the lock: the next resolve's note is not wiped (the details set none)
   unlock(&ageLock);
   if (rc != 0) out->formatCount = 0;   // the play screen goes by ageGate
   return rc;
}

static int postAccountBrowse(const char *body, int bodyLen, const char *what, int nextPage, int channels,
                             SearchResults *out)
{
   int respLen = 0;
   char *resp = postAccountRaw(BROWSE_URL, body, bodyLen, what, RESP_CAP, &respLen);
   if (!resp) return -1;
   parseTileResults(resp, respLen, channels, out);
   logInfo("[yt] account %s %s: %d %s, next page %s\n", what, nextPage ? "next page" : "page 1", out->count,
           channels ? "channels" : "videos", out->continuation[0] ? "yes" : "no");
   free(resp);
   return 0;
}

static int fetchAccountFeed(AccountFeed feed, const char *continuation, SearchResults *out)
{
   memset(out, 0, sizeof *out);
   if (feed < 0 || feed >= ACCOUNT_FEED_COUNT) return -1;
   const char *gl = getContentRegionCode();
   char body[MAX_CONTINUATION + 512];
   int bodyLen = continuation ? snprintf(body, sizeof body, TV_CONTINUATION_BODY_FMT, gl, continuation)
                              : snprintf(body, sizeof body, TV_BROWSE_BODY_FMT, gl, ACCOUNT_BROWSE_IDS[feed]);
   if (bodyLen < 0 || bodyLen >= (int)sizeof body) return refuseBody(bodyLen, out);
   return postAccountBrowse(body, bodyLen, ACCOUNT_BROWSE_IDS[feed], continuation != NULL,
                            feed == ACCOUNT_FEED_CHANNELS, out);
}

// ---- the account's playlists ----

#define PLAYLIST_PAGES 5   // the Library's playlist list is read this many pages deep at the most

// an id as it goes into "VL<id>" and a JSON string: letters, digits, '-' and '_' only, with room for the "VL"
static int isPlaylistId(const char *id)
{
   int length = (int)strlen(id);
   if (length < 2 || length > ACCOUNT_PLAYLIST_ID_CAP - 3) return 0;
   for (const char *p = id; *p; p++) if (!isIdChar(*p)) return 0;
   return 1;
}

// The playlists of one reply of FEplaylist_aggregation, from index `count` on. Returns the new count.
static int parsePlaylistTiles(const char *resp, int respLen, AccountPlaylistInfo *out, int count, int cap)
{
   const char *end = resp + respLen;
   static const char TILE[] = "\"tileRenderer\":{", META[] = "\"tileMetadataRenderer\":{", TITLE[] = "\"title\":{";
   static const char OVERLAY[] = "\"thumbnailOverlayTimeStatusRenderer\":{";
   for (const char *at = resp; count < cap && (at = findIn(at, end, TILE)) != NULL; ) {
      const char *open = at + sizeof TILE - 2, *close = objectEnd(open, end);
      at = close;
      if (!findIn(open, close, "\"contentType\":\"TILE_CONTENT_TYPE_PLAYLIST\"")) continue;
      AccountPlaylistInfo *list = &out[count];
      memset(list, 0, sizeof *list);
      if (!jsonString(open, close, "contentId", list->id, sizeof list->id) || !isPlaylistId(list->id)) continue;
      if (strcmp(list->id, "WL") == 0) continue;   // Watch Later has a page of its own
      int known = 0;
      for (int i = 0; i < count; i++) if (strcmp(out[i].id, list->id) == 0) known = 1;
      if (known) continue;
      const char *meta = findIn(open, close, META);
      if (meta) {
         const char *metaEnd = objectEnd(meta + sizeof META - 2, close);
         const char *title = findIn(meta, metaEnd, TITLE);
         if (title) readTextObject(title, objectEnd(title + sizeof TITLE - 2, metaEnd), list->title, sizeof list->title);
      }
      const char *overlay = findIn(open, close, OVERLAY);
      if (overlay) {
         const char *overlayOpen = overlay + sizeof OVERLAY - 2;
         readTextObject(overlayOpen, objectEnd(overlayOpen, close), list->count, sizeof list->count);
      }
      if (!list->title[0]) strCopy(list->title, sizeof list->title, strcmp(list->id, "LL") == 0 ? "Liked videos" : list->id);
      count++;
   }
   return count;
}

static int fetchAccountPlaylists(AccountPlaylistInfo *out, int cap)
{
   const char *gl = getContentRegionCode();
   char *body = (char *)malloc(MAX_CONTINUATION + 512), *token = (char *)malloc(MAX_CONTINUATION);
   if (!body || !token) { free(body); free(token); return -1; }
   int count = 0, failed = 0;
   token[0] = 0;
   for (int page = 0; page < PLAYLIST_PAGES && count < cap; page++) {
      int bodyLen = token[0] ? snprintf(body, MAX_CONTINUATION + 512, TV_CONTINUATION_BODY_FMT, gl, token)
                             : snprintf(body, MAX_CONTINUATION + 512, TV_BROWSE_BODY_FMT, gl, "FEplaylist_aggregation");
      if (bodyLen < 0 || bodyLen >= MAX_CONTINUATION + 512) break;
      int respLen = 0;
      char *resp = postAccountRaw(BROWSE_URL, body, bodyLen, "playlists", RESP_CAP, &respLen);
      if (!resp) { failed = page == 0; break; }
      count = parsePlaylistTiles(resp, respLen, out, count, cap);
      token[0] = 0;
      static const char NEXT[] = "\"nextContinuationData\":{";
      const char *last = NULL;
      for (const char *at = resp; (at = findIn(at, resp + respLen, NEXT)) != NULL; at += sizeof NEXT - 1) last = at;
      if (last) jsonString(last, resp + respLen, "continuation", token, MAX_CONTINUATION);
      free(resp);
      if (!token[0]) break;
   }
   free(body);
   free(token);
   if (failed) return -1;
   logInfo("[yt] account playlists: %d\n", count);
   return count;
}

static int fetchAccountPlaylistVideos(const char *playlistId, const char *continuation, SearchResults *out)
{
   memset(out, 0, sizeof *out);
   if (!continuation && !isPlaylistId(playlistId)) return -1;
   const char *gl = getContentRegionCode();
   char body[MAX_CONTINUATION + 512], browseId[ACCOUNT_PLAYLIST_ID_CAP + 2];
   snprintf(browseId, sizeof browseId, "VL%s", playlistId);
   int bodyLen = continuation ? snprintf(body, sizeof body, TV_CONTINUATION_BODY_FMT, gl, continuation)
                              : snprintf(body, sizeof body, TV_BROWSE_BODY_FMT, gl, browseId);
   if (bodyLen < 0 || bodyLen >= (int)sizeof body) return refuseBody(bodyLen, out);
   return postAccountBrowse(body, bodyLen, "playlist", continuation != NULL, 0, out);
}

// ---- changes to the signed-in account ----
//
// What the TV app sends for the same buttons: its Watch Later entries are a playlist edit of "WL" (the tiles' own
// long-press menu carries exactly that playlistEditEndpoint), a subscription is subscription/subscribe with the
// channel's id. YouTube answers both with "STATUS_SUCCEEDED" when it took them.

#define EDIT_PLAYLIST_URL "https://www.youtube.com/youtubei/v1/browse/edit_playlist?prettyPrint=false"
#define SUBSCRIBE_URL     "https://www.youtube.com/youtubei/v1/subscription/subscribe?prettyPrint=false"
#define UNSUBSCRIBE_URL   "https://www.youtube.com/youtubei/v1/subscription/unsubscribe?prettyPrint=false"
#define ACTION_REPLY_CAP  (256 * 1024)

static int isChannelId(const char *id)
{
   if (strncmp(id, "UC", 2) != 0 || strlen(id) != 24) return 0;
   for (const char *p = id; *p; p++) if (!isIdChar(*p)) return 0;
   return 1;
}

static int changeAccountOnYouTube(AccountAction action, const char *id)
{
   int isVideo = action == ACCOUNT_ADD_WATCH_LATER || action == ACCOUNT_REMOVE_WATCH_LATER;
   char videoId[16];
   if (isVideo ? !extractVideoId(id, videoId, sizeof videoId) : !isChannelId(id)) {
      logError("[yt] account change refused: not a %s id\n", isVideo ? "video" : "channel");
      return -1;
   }
   const char *gl = getContentRegionCode(), *url, *what;
   char body[1024];
   if (action == ACCOUNT_ADD_WATCH_LATER) {
      url = EDIT_PLAYLIST_URL; what = "Watch Later add";
      snprintf(body, sizeof body, TV_CONTEXT_FMT ",\"playlistId\":\"WL\",\"actions\":[{\"action\":\"ACTION_ADD_VIDEO\","
               "\"addedVideoId\":\"%s\"}]}", gl, videoId);
   } else if (action == ACCOUNT_REMOVE_WATCH_LATER) {
      url = EDIT_PLAYLIST_URL; what = "Watch Later remove";
      snprintf(body, sizeof body, TV_CONTEXT_FMT ",\"playlistId\":\"WL\",\"actions\":[{\"action\":"
               "\"ACTION_REMOVE_VIDEO_BY_VIDEO_ID\",\"removedVideoId\":\"%s\"}]}", gl, videoId);
   } else {
      url = action == ACCOUNT_SUBSCRIBE ? SUBSCRIBE_URL : UNSUBSCRIBE_URL;
      what = action == ACCOUNT_SUBSCRIBE ? "subscribe" : "unsubscribe";
      snprintf(body, sizeof body, TV_CONTEXT_FMT ",\"channelIds\":[\"%s\"]}", gl, id);
   }

   char *authorization = (char *)malloc(AUTHORIZATION_CAP);
   char *resp = (char *)malloc(ACTION_REPLY_CAP);
   if (!authorization || !resp) { free(authorization); free(resp); return -1; }
   Speaker speaker;   // (V4.0.2) the channel picked under Account follows and keeps, not the Google account
   speakAs(&speaker, body, (int)strlen(body), 0);
   int rc = -1;
   for (int attempt = 0; attempt < 2; attempt++) {
      if (getAccountAuthorization(authorization, AUTHORIZATION_CAP) != 0) {
         logWarn("[yt] account %s: not signed in, or the sign-in could not be renewed\n", what);
         break;
      }
      HttpHeader headers[7] = {
         { "Content-Type", "application/json" },
         { "User-Agent", ACCOUNT_TV_USER_AGENT },
         { "X-YouTube-Client-Name", "7" },
         { "X-YouTube-Client-Version", ACCOUNT_TV_CLIENT_VERSION },
         { "Authorization", authorization },
         { "Accept-Encoding", "identity" },
         { "X-Goog-PageId", speaker.pageId },
      };
      int respLen = 0, status = 0;
      rc = fetchHttp("POST", url, headers, speaker.pageId[0] ? 7 : 6, speaker.body ? speaker.body : body,
                     speaker.bodyLength, resp, ACTION_REPLY_CAP, &respLen, &status);
      if (rc < 0) { logError("[yt] account %s: no answer (rc=%d)\n", what, rc); break; }
      if (status == 401 && attempt == 0) { dropAccountAccess(); continue; }
      int took = status == 200 && findIn(resp, resp + respLen, "STATUS_SUCCEEDED") != NULL;
      // a subscribe answers with the button's new state rather than a status: 200 without an error is taken
      if (status == 200 && !took && !isVideo && !findIn(resp, resp + respLen, "\"error\"")) took = 1;
      logInfo("[yt] account %s: HTTP %d, %s\n", what, status, took ? "done" : "not taken");
      rc = took ? 0 : -1;
      break;
   }
   memset(authorization, 0, AUTHORIZATION_CAP);
   free(authorization);
   free(resp);
   dropSpeaker(&speaker);
   return rc;
}

// ---- the Live page ----

#define LIVE_BROWSE_ID     "UC4R8DWoMoI7CAwX8_LjQHig"   // YouTube's own Live destination, what youtube.com/live shows
#define LIVE_SEARCH_PARAMS "EgJAAQ=="                    // the search filter "Live" (protobuf 12 02 40 01)
#define LIVE_SESSION_CAP   96                            // a session is 44 characters

typedef enum { LIVE_KIND_BROWSE, LIVE_KIND_SEARCH } LiveKind;

// The chips' sources, in LiveCategory order (keep in sync). Popular, Gaming, Sports and News are shelves of the Live
// destination - "Live Now", "Live Now - Gaming" and so on; params = "livetab" plus the shelf's number - whose next
// pages come only with page 1's session echoed back. Podcasts and Music are live searches, which page without one.
// A shelf whose page 1 has fewer live streams than fallbackBelow is topped up by a live search: Popular, Gaming and
// Sports only if their shelf ever comes back empty (YouTube can retire a shelf, as it retired FEtrending); News
// whenever it is thin - it is empty or holds a few streams in many regions - and with the region's own word for
// news (fallbackQuery NULL, see newsWord).
static const struct {
   LiveKind    kind;
   const char *name;            // for the log
   const char *idOrQuery;       // the browseId, or the search query
   const char *params;
   const char *fallbackQuery;
   int         fallbackBelow;
} LIVE_FEEDS[LIVE_COUNT] = {
   { LIVE_KIND_BROWSE, "popular",  LIVE_BROWSE_ID, "EgdsaXZldGFikgEDCKEK", "live",   1 },   // LIVE_POPULAR: shelf 1313
   { LIVE_KIND_BROWSE, "gaming",   LIVE_BROWSE_ID, "EgdsaXZldGFikgEDCJ8K", "gaming", 1 },   // LIVE_GAMING: 1311
   { LIVE_KIND_BROWSE, "sports",   LIVE_BROWSE_ID, "EgdsaXZldGFikgEDCKAK", "sports", 1 },   // LIVE_SPORTS: 1312
   { LIVE_KIND_SEARCH, "podcasts", "podcast",      LIVE_SEARCH_PARAMS,     NULL,     0 },   // LIVE_PODCASTS
   { LIVE_KIND_BROWSE, "news",     LIVE_BROWSE_ID, "EgdsaXZldGFikgEDCKUK", NULL,     6 },   // LIVE_NEWS: 1317
   { LIVE_KIND_SEARCH, "music",    "music",        LIVE_SEARCH_PARAMS,     NULL,     0 },   // LIVE_MUSIC
};

// The word a viewer in each region would search news with, for the News chip's fallback: an English "news" search
// finds NBC, CBS and Times Now from anywhere (probed: RU "новости" gave 13 Russian streams of 20, DE "nachrichten"
// put WELT first). UTF-8, written as escapes so this file stays ASCII; a literal is split where the next letter
// would read as part of a hex escape. jsonEscape passes the bytes through as they are, which JSON allows. Codes
// not listed search "news"; a code the region table no longer has never gets here.
static const struct { const char *codes, *word; } NEWS_WORDS[] = {
   { "DE AT CH", "nachrichten" },
   { "FR",       "actualit\xc3\xa9" "s" },                                               // actualités
   { "IT",       "notizie" },
   { "ES MX",    "noticias" },
   { "PT BR",    "not\xc3\xad" "cias" },                                                 // notícias
   { "NL BE",    "nieuws" },
   { "PL",       "wiadomo\xc5\x9b" "ci" },                                               // wiadomości
   { "CZ",       "zpr\xc3\xa1" "vy" },                                                   // zprávy
   { "TR",       "haber" },
   { "RU",       "\xd0\xbd\xd0\xbe\xd0\xb2\xd0\xbe\xd1\x81\xd1\x82\xd0\xb8" },           // новости
   { "UA BG",    "\xd0\xbd\xd0\xbe\xd0\xb2\xd0\xb8\xd0\xbd\xd0\xb8" },                   // новини
   { "RS",       "\xd0\xb2\xd0\xb5\xd1\x81\xd1\x82\xd0\xb8" },                           // вести
   { "HR",       "vijesti" },
   { "GR",       "\xce\xb5\xce\xb9\xce\xb4\xce\xae\xcf\x83\xce\xb5\xce\xb9\xcf\x82" },   // ειδήσεις
   { "SE NO",    "nyheter" },
   { "DK",       "nyheder" },
   { "FI",       "uutiset" },
   { "HU",       "h\xc3\xad" "rek" },                                                    // hírek
   { "RO",       "\xc8\x99" "tiri" },                                                    // știri
   { "JP",       "\xe3\x83\x8b\xe3\x83\xa5\xe3\x83\xbc\xe3\x82\xb9" },                   // ニュース
   { "KR",       "\xeb\x89\xb4\xec\x8a\xa4" },                                           // 뉴스
};

// (Test 16) Popular in a German-speaking region: a live search for "live deutsch" in place of the Live destination's
// shelf, which lists the same world-wide mix for every region and language (probed 2026-11-12, gl=DE with hl=en and
// hl=de alike: German, Turkish, US and Telugu streams side by side). The search gave WELT, euronews deutsch, Vatican
// News Deutsch and German 24/7 channels; plain "live" was as mixed as the shelf. Only the regions probed are listed:
// any other keeps the shelf.
static const struct { const char *codes, *query; } LIVE_LOCAL_QUERIES[] = {
   { "DE AT CH", "live deutsch" },
};

static const char *liveLocalQuery(const char *gl)
{
   for (unsigned i = 0; i < sizeof LIVE_LOCAL_QUERIES / sizeof LIVE_LOCAL_QUERIES[0]; i++)
      for (const char *code = LIVE_LOCAL_QUERIES[i].codes; code[0] && code[1]; code += code[2] ? 3 : 2)
         if (code[0] == gl[0] && code[1] == gl[1]) return LIVE_LOCAL_QUERIES[i].query;
   return NULL;
}

static const char *newsWord(const char *gl)
{
   for (unsigned i = 0; i < sizeof NEWS_WORDS / sizeof NEWS_WORDS[0]; i++)
      for (const char *code = NEWS_WORDS[i].codes; code[0] && code[1]; code += code[2] ? 3 : 2)
         if (code[0] == gl[0] && code[1] == gl[1]) return NEWS_WORDS[i].word;
   return "news";
}

// Live for a language of India (content-focus=): every chip is a live search for "<language> <topic>" with gl=IN -
// the Live destination's shelves mix every language. In LiveCategory order.
static const char *LIVE_FOCUS_TOPICS[LIVE_COUNT] = { "live", "gaming", "sports", "podcast", "news", "songs" };

// A live next-page token says which kind of request it continues, and the next page goes wherever that says -
// never guessed from whether a session is present: "b|<session>|<token>" continues a shelf, whose YouTube token is
// bound to the session of the reply that handed it out (sent back as X-Goog-Visitor-Id), and "s|<token>" continues
// a live search. '|' occurs in neither a token nor a session. The grid stores and returns it untouched.

// Turns the YouTube token in `token` into a live token in place: a shelf's when session is set, a search's when it
// is NULL. 0 done; -1, with the token cleared so the list ends here, when it would not fit or cannot be wrapped.
static int wrapLiveToken(char *token, int cap, const char *session)
{
   int tokenLength = (int)strlen(token);
   int sessionLength = session ? (int)strlen(session) : 0;
   int prefix = session ? 3 + sessionLength : 2;
   if (strchr(token, '|') || tokenLength + prefix >= cap) { token[0] = 0; return -1; }
   memmove(token + prefix, token, tokenLength + 1);   // no 4 KB copy on the 64 KB worker stack
   token[0] = session ? 'b' : 's';
   token[1] = '|';
   if (session) { memcpy(token + 2, session, sessionLength); token[2 + sessionLength] = '|'; }
   return 0;
}

// The YouTube token inside a live token, with *browse set and - for a shelf - its session copied into session.
// NULL for anything that is not a well-formed live token, including a session that would not pass as a header.
static const char *splitLiveToken(const char *continuation, int *browse, char *session, int cap)
{
   session[0] = 0;
   if (continuation[0] == 's' && continuation[1] == '|') {
      *browse = 0;
      return continuation[2] ? continuation + 2 : NULL;
   }
   if (continuation[0] != 'b' || continuation[1] != '|') return NULL;
   const char *start = continuation + 2, *bar = strchr(start, '|');
   int length = bar ? (int)(bar - start) : 0;
   if (length <= 0 || length >= cap || !bar[1]) return NULL;
   memcpy(session, start, length);
   session[length] = 0;
   if (!isSessionToken(session)) { session[0] = 0; return NULL; }
   *browse = 1;
   return bar + 1;
}

// Live streams only, from index `from` on: drops the stream that ended seconds before the shelf was built (it comes
// back as a video with a duration) and anything upcoming. Compacts in place; returns how many are left from `from`.
static int keepLiveOnly(SearchResults *out, int from)
{
   int kept = from;
   for (int i = from; i < out->count; i++) {
      if (!out->items[i].isLive) continue;
      if (kept != i) out->items[kept] = out->items[i];
      kept++;
   }
   out->count = kept;
   return kept - from;
}

static int fetchLive(LiveCategory category, const char *continuation, SearchResults *out, int (*stopped)(void))
{
   if (category < 0 || category >= LIVE_COUNT) { memset(out, 0, sizeof *out); return -1; }
   const char *gl, *focusWord;
   getContentFocus(&gl, &focusWord);   // read once: every request of this call uses these values
   const char *name = LIVE_FEEDS[category].name;
   char body[MAX_CONTINUATION + 512];
   char sent[LIVE_SESSION_CAP] = "", reply[LIVE_SESSION_CAP] = "";
   char escaped[256];
   int browse = LIVE_FEEDS[category].kind == LIVE_KIND_BROWSE;
   int bodyLen;
   WebRequest request = { NULL, NULL, NULL, 0, 0 };

   if (!continuation) {
      const char *idOrQuery = LIVE_FEEDS[category].idOrQuery, *params = LIVE_FEEDS[category].params;
      const char *local = category == LIVE_POPULAR ? liveLocalQuery(gl) : NULL;   // (Test 16) the region's own
      char focusQuery[96];
      if (focusWord) {
         snprintf(focusQuery, sizeof focusQuery, "%s %s", focusWord, LIVE_FOCUS_TOPICS[category]);
         local = focusQuery;
      }
      if (local) { browse = 0; idOrQuery = local; params = LIVE_SEARCH_PARAMS; }
      jsonEscape(idOrQuery, escaped, sizeof escaped);
      if (browse) bodyLen = snprintf(body, sizeof body, TRENDING_BODY_FMT, gl, escaped, params);
      else        bodyLen = snprintf(body, sizeof body, SEARCH_BODY_FMT, gl, escaped, params);
      request.pageOneGl = gl;
   } else {
      const char *token = splitLiveToken(continuation, &browse, sent, sizeof sent);
      if (!token) {   // not ours: end the list quietly rather than send YouTube something it cannot answer
         logError("[yt] live %s: not a live next-page token, the list ends here\n", name);
         memset(out, 0, sizeof *out);
         return 0;
      }
      bodyLen = snprintf(body, sizeof body, CONTINUATION_BODY_FMT, gl, token);
      if (browse) request.visitorId = sent;
   }
   if (bodyLen < 0 || bodyLen >= (int)sizeof body) return refuseBody(bodyLen, out);
   if (browse) { request.replyVisitor = reply; request.replyVisitorCap = sizeof reply; }

   int rc = postAndParseWith(browse ? BROWSE_URL : SEARCH_URL, body, bodyLen, &request, out);
   int fallbackBelow = (continuation || focusWord) ? 0 : LIVE_FEEDS[category].fallbackBelow;
   // a shelf YouTube has retired may answer with an HTTP error instead of an empty page (FEtrending now says 400):
   // a page 1 that has a fallback goes on to it; a lost connection (rc above -100) fails as every list does
   if (rc < 0 && (fallbackBelow == 0 || rc > -100)) {
      logError("[yt] live %s gl=%s %s failed rc=%d\n", name, gl, continuation ? "next page" : "page 1", rc);
      return rc;
   }
   char note[128] = "";   // what else happened, for the log line
   if (rc < 0) snprintf(note, sizeof note, ", the shelf answered HTTP %d", -rc);
   int parsed = out->count;
   int live = keepLiveOnly(out, 0);   // the shelf's own count, logged as such
   int tokenIsBrowse = browse;

   if (live < fallbackBelow) {
      const char *word = LIVE_FEEDS[category].fallbackQuery ? LIVE_FEEDS[category].fallbackQuery : newsWord(gl);
      int noted = (int)strlen(note);
      if (stopped && stopped()) {   // the page was switched away from: its result is thrown away anyway
         snprintf(note + noted, sizeof note - noted, ", stopped before the fallback search");
      } else {
         jsonEscape(word, escaped, sizeof escaped);
         bodyLen = snprintf(body, sizeof body, SEARCH_BODY_FMT, gl, escaped, LIVE_SEARCH_PARAMS);
         WebRequest fallback = { gl, NULL, NULL, 0, 1 };
         int before = out->count;
         int fallbackRc = (bodyLen >= 0 && bodyLen < (int)sizeof body) ? postAndParseWith(SEARCH_URL, body, bodyLen, &fallback, out) : -1;
         if (fallbackRc == 0) {
            // the shelf's own streams first, the search's after them; the list pages on with the search's token
            int added = keepLiveOnly(out, before);
            snprintf(note + noted, sizeof note - noted, ", fallback search \"%s\": +%d live", word, added);
            tokenIsBrowse = 0;
            rc = 0;
         } else {   // out is as the shelf left it, its own next-page token included
            snprintf(note + noted, sizeof note - noted, ", fallback search \"%s\" failed rc=%d", word, fallbackRc);
         }
      }
      if (rc < 0) {   // neither the shelf nor its fallback answered
         logError("[yt] live %s gl=%s page 1 failed%s\n", name, gl, note);
         return rc;
      }
   }

   // every reply brings a new session, and the next page wants this one; a reply without one leaves the one sent
   // in force. A shelf token with no session would only fetch an empty page, so the list ends instead (echo=0).
   const char *session = reply[0] ? reply : sent;
   if (tokenIsBrowse && !session[0]) out->continuation[0] = 0;
   int tooLong = out->continuation[0] && wrapLiveToken(out->continuation, sizeof out->continuation, tokenIsBrowse ? session : NULL) != 0;
   logInfo("[yt] live %s gl=%s %s: parsed %d, live %d%s, next=%d%s%s\n", name, gl, continuation ? "next page" : "page 1",
           parsed, live, note, out->continuation[0] ? 1 : 0,
           tokenIsBrowse ? (session[0] ? ", echo=1" : ", echo=0") : "", tooLong ? ", token too long - the list ends" : "");
   return 0;
}

const Extractor youtubeExtractor = { "youtube", matches, extract, search, fetchTrending, getChannel, fetchLive,
                                     fetchAccountFeed, changeAccountOnYouTube, fetchAccountPlaylists,
                                     fetchAccountPlaylistVideos, fetchShorts };
