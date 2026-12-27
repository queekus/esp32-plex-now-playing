// Runs on a PC:  see run.sh
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "now_playing.h"

#define SESSION(user, state, key, rest) \
    "{\"sessionKey\":\"" key "\",\"ratingKey\":\"9" key "\"," rest ",\"User\":{\"id\":\"1\",\"title\":\"" user \
    "\"},\"Player\":{\"state\":\"" state "\",\"title\":\"TV\"}}"
#define BOX(items) "{\"MediaContainer\":{\"size\":1,\"Metadata\":[" items "]}}"
#define MOVIE "\"type\":\"movie\",\"title\":\"Heat\",\"year\":1995,\"viewOffset\":600000,\"duration\":10200000"
#define EPISODE "\"type\":\"episode\",\"title\":\"Ozymandias\",\"grandparentTitle\":\"Breaking Bad\"," \
    "\"parentIndex\":5,\"index\":14,\"viewOffset\":\"61000\",\"duration\":\"2880000\""
#define TRACK "\"type\":\"track\",\"title\":\"Hyperballad\",\"grandparentTitle\":\"Björk\",\"parentTitle\":\"Post\"," \
    "\"viewOffset\":1000,\"duration\":321000"
#define LIVE "\"type\":\"episode\",\"title\":\"News\",\"live\":\"1\",\"viewOffset\":5000,\"Media\":[{\"duration\":99}]"

static now_playing_t parse(const char *json)
{
    now_playing_t np;
    assert(np_parse_sessions(json, "Alex", &np));
    return np;
}

int main(void)
{
    now_playing_t np;
    assert(!np_parse_sessions("<html>", "Alex", &np));
    assert(!np_parse_sessions("", "Alex", &np));
    assert(!np_parse_sessions("[]", "Alex", &np));
    assert(parse("{\"MediaContainer\":{\"size\":0}}").state == NP_NONE);

    // Other people's sessions are ignored
    assert(parse(BOX(SESSION("Someone", "playing", "1", MOVIE))).state == NP_NONE);

    np = parse(BOX(SESSION("Someone", "playing", "1", MOVIE) "," SESSION("alex", "playing", "2", EPISODE)));
    assert(np.state == NP_PLAYING && np.offset_ms == 61000 && np.duration_ms == 2880000);
    assert(!strcmp(np.title, "Breaking Bad") && !strcmp(np.subtitle, "S5 E14 • Ozymandias"));

    np = parse(BOX(SESSION("Alex", "paused", "1", MOVIE)));
    assert(np.state == NP_PAUSED && !strcmp(np.title, "Heat") && !strcmp(np.subtitle, "1995"));

    // Playing wins over paused, in either order
    np = parse(BOX(SESSION("Alex", "paused", "1", MOVIE) "," SESSION("Alex", "playing", "2", TRACK)));
    assert(!strcmp(np.title, "Hyperballad") && !strcmp(np.subtitle, "Björk • Post"));
    np = parse(BOX(SESSION("Alex", "playing", "2", TRACK) "," SESSION("Alex", "paused", "1", MOVIE)));
    assert(!strcmp(np.title, "Hyperballad"));

    np = parse(BOX(SESSION("Alex", "playing", "3", LIVE)));
    assert(np.state == NP_PLAYING && np.duration_ms == 0 && !strcmp(np.title, "News"));

    // Progress between polls
    np_clock_t c = {0};
    np = parse(BOX(SESSION("Alex", "playing", "1", MOVIE)));
    np_clock_update(&c, &np, 1000);
    assert(np_clock_position(&c, 1000) == 600000 && np_clock_position(&c, 4000) == 603000);
    np_clock_update(&c, &np, 5000);                       // same old report: keep counting
    assert(np_clock_position(&c, 6000) == 605000);
    np.offset_ms = 610500; np_clock_update(&c, &np, 11000); // close: no twitch
    assert(np_clock_position(&c, 11000) == 610000);
    np.offset_ms = 300000; np_clock_update(&c, &np, 12000); // seek back
    assert(np_clock_position(&c, 13000) == 301000);
    np.state = NP_PAUSED; np.offset_ms = 301500; np_clock_update(&c, &np, 14000);
    assert(np_clock_position(&c, 99000) == 301500);
    np.state = NP_PLAYING; np_clock_update(&c, &np, 100000); // resume
    assert(np_clock_position(&c, 101000) == 302500);
    assert(np_clock_position(&c, 100000000) == np.duration_ms);
    now_playing_t none = {0};
    np_clock_update(&c, &none, 200000);
    np_clock_update(&c, &np, 300000);                     // same item again after a gap
    assert(np_clock_position(&c, 300000) == 301500);

    char t[24];
    np_format_time(3723000, t, sizeof(t)); assert(!strcmp(t, "1:02:03"));
    np_format_time(245000, t, sizeof(t)); assert(!strcmp(t, "4:05"));

    // Long UTF-8 titles are cut between characters
    char json[4096], longt[1200] = "";
    for (int i = 0; i < 300; i++) strcat(longt, "é");
    snprintf(json, sizeof(json), "{\"MediaContainer\":{\"Metadata\":[{\"type\":\"movie\",\"title\":\"%s\","
             "\"User\":{\"title\":\"Alex\"}}]}}", longt);
    np = parse(json);
    assert(strlen(np.title) == 158);

    static plex_server_t s[4];
    const char *res =
        "[{\"name\":\"TV\",\"provides\":\"player\",\"owned\":true,\"connections\":[]},"
        "{\"name\":\"Friend\",\"provides\":\"server\",\"owned\":false,\"accessToken\":\"x\",\"connections\":[]},"
        "{\"name\":\"Home\",\"provides\":\"server\",\"owned\":true,\"accessToken\":\"tok\",\"connections\":["
        "{\"address\":\"5.6.7.8\",\"port\":32400,\"uri\":\"https://5-6-7-8.h.plex.direct:32400\",\"local\":false,\"relay\":false},"
        "{\"address\":\"9.9.9.9\",\"port\":443,\"uri\":\"https://relay.plex.direct:443\",\"local\":false,\"relay\":true},"
        "{\"address\":\"192.168.1.5\",\"port\":32400,\"uri\":\"https://192-168-1-5.h.plex.direct:32400\",\"local\":true,\"relay\":false}]}]";
    assert(plex_parse_servers(res, s, 4) == 1);
    assert(!strcmp(s[0].token, "tok") && s[0].count == 3);
    assert(!strcmp(s[0].url[0], "https://192-168-1-5.h.plex.direct:32400"));
    assert(!strcmp(s[0].url[1], "http://192.168.1.5:32400"));
    assert(!strcmp(s[0].url[2], "https://5-6-7-8.h.plex.direct:32400"));
    assert(plex_parse_servers("{\"errors\":[]}", s, 4) == -1);
    puts("all passed");
    return 0;
}
