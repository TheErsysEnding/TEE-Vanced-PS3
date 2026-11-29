// extractor - registry of site extractors (see extractor.h).
#include "extractor.h"

extern const Extractor youtubeExtractor;
extern const Extractor localExtractor;   // (V3.0.0) "local:<id>": the app's own downloads

// registration order = match priority. new sources are added here. The local source claims only "local:" inputs and
// has none of the feeds, which the loops below skip.
static const Extractor *const registry[] = {
   &localExtractor,
   &youtubeExtractor,
};

const Extractor *findExtractor(const char *input)
{
   for (unsigned i = 0; i < sizeof registry / sizeof registry[0]; i++)
      if (registry[i]->matches(input))
         return registry[i];
   return 0;
}

int searchVideos(const char *query, SortOrder sort, const char *continuation, SearchResults *out)
{
   for (unsigned i = 0; i < sizeof registry / sizeof registry[0]; i++)
      if (registry[i]->search)
         return registry[i]->search(query, sort, continuation, out);
   return -1;
}

int getTrending(TrendingCategory category, const char *continuation, SearchResults *out)
{
   for (unsigned i = 0; i < sizeof registry / sizeof registry[0]; i++)
      if (registry[i]->getTrending)
         return registry[i]->getTrending(category, continuation, out);
   return -1;
}

int getChannelVideos(const char *channelId, const char *token, SearchResults *out)
{
   for (unsigned i = 0; i < sizeof registry / sizeof registry[0]; i++)
      if (registry[i]->getChannel)
         return registry[i]->getChannel(channelId, token, out);
   return -1;
}

int getAccountFeed(AccountFeed feed, const char *continuation, SearchResults *out)
{
   for (unsigned i = 0; i < sizeof registry / sizeof registry[0]; i++)
      if (registry[i]->getAccount)
         return registry[i]->getAccount(feed, continuation, out);
   return -1;
}

int changeAccount(AccountAction action, const char *id)
{
   for (unsigned i = 0; i < sizeof registry / sizeof registry[0]; i++)
      if (registry[i]->changeAccount)
         return registry[i]->changeAccount(action, id);
   return -1;
}

int getAccountPlaylists(AccountPlaylistInfo *out, int cap)
{
   for (unsigned i = 0; i < sizeof registry / sizeof registry[0]; i++)
      if (registry[i]->getAccountPlaylists)
         return registry[i]->getAccountPlaylists(out, cap);
   return -1;
}

int getAccountPlaylistVideos(const char *playlistId, const char *continuation, SearchResults *out)
{
   for (unsigned i = 0; i < sizeof registry / sizeof registry[0]; i++)
      if (registry[i]->getAccountPlaylist)
         return registry[i]->getAccountPlaylist(playlistId, continuation, out);
   return -1;
}

int getShortsFeed(const char *continuation, SearchResults *out)   // (V3.1.1 Test 34)
{
   for (unsigned i = 0; i < sizeof registry / sizeof registry[0]; i++)
      if (registry[i]->getShorts)
         return registry[i]->getShorts(continuation, out);
   return -1;
}

int getLiveFeed(LiveCategory category, const char *continuation, SearchResults *out, int (*stopped)(void))
{
   for (unsigned i = 0; i < sizeof registry / sizeof registry[0]; i++)
      if (registry[i]->getLive)
         return registry[i]->getLive(category, continuation, out, stopped);
   return -1;
}
