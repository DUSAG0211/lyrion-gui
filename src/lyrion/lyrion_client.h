#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFiClient.h>
#include <vector>

struct LyrionPlayer { String id,name; bool connected=false; };
struct LyrionTrack {
    int id=0, albumId=0, trackNum=0; String title,artist,album,url,coverId; float duration=0;
};
struct LyrionAlbum { int id=0, year=0; String artworkTrackId; String album,artist,coverId; };
struct LyrionArtist { int id=0; String portraitId, name; };
struct LyrionBrowseAction {
    bool valid=false;
    std::vector<String> parts;
};
struct LyrionBrowseItem {
    String id,text,type,icon;
    LyrionBrowseAction go;
    LyrionBrowseAction play;
    bool back=false;
    uint8_t inputChars=0;
};
struct LyrionBrowsePage {
    String title;
    std::vector<LyrionBrowseItem> items;
    LyrionBrowseAction basePlay;
};

struct LyrionStatus {
    bool valid=false,connected=false,playing=false,paused=false;
    String title,artist,album,coverId,trackId;
    float duration=0,elapsed=0;
    int volume=0,playlistIndex=-1,playlistTracks=0;
};

class LyrionClient {
public:
    bool begin(const char*,uint16_t);
    bool getPlayers(std::vector<LyrionPlayer>&);
    bool getStatus(const String&,LyrionStatus&);
    bool search(const String&,std::vector<LyrionArtist>&,std::vector<LyrionAlbum>&,std::vector<LyrionTrack>&);
    bool getMyApps(const String&,std::vector<LyrionBrowseItem>&);
    bool getRadios(std::vector<LyrionBrowseItem>&);
    bool searchRadios(const String&,std::vector<LyrionBrowseItem>&);
    bool getFavorites(std::vector<LyrionBrowseItem>&);
    bool browse(const String&,const std::vector<String>&,LyrionBrowsePage&);
    bool execute(const String&,const std::vector<String>&);
    bool getArtists(int,int,std::vector<LyrionArtist>&,bool albumArtists=true);
    bool getAlbums(int,int,std::vector<LyrionAlbum>&);
    bool getAlbumsByArtist(int,int,int,std::vector<LyrionAlbum>&);
    bool getAlbumTracks(int,std::vector<LyrionTrack>&);
    bool playTrack(const String&,int);
    bool addTrack(const String&,int);
    bool insertTrack(const String&,int);
    bool playAlbum(const String&,int);
    bool addAlbum(const String&,int);
    bool insertAlbum(const String&,int);
    bool playPause(const String&,bool);
    bool next(const String&); bool previous(const String&);
    bool setVolume(const String&,int);
    bool seek(const String&,float);

    bool startSubscription(const String&, uint16_t cliPort=9090);
    bool pollSubscription(LyrionStatus&);
    void stopSubscription();
    bool subscriptionConnected() { return cli.connected(); }
    bool reconnectSubscription();

    String coverUrl(const String&) const;
    String currentCoverUrl(const String&) const;
    String artistPortraitUrl(const String&) const;
    static String dec(const String&);
private:
    String host; uint16_t port=9000; uint32_t rid=1;
    WiFiClient cli;
    String subPlayer;
    LyrionStatus subStatus;
    char subLine[4096]{};
    size_t subLineLen=0;
    bool command(const String&,std::initializer_list<String>,JsonDocument&);
    bool request(const String&,JsonArray,JsonDocument&,uint32_t connectTimeout=700,uint32_t responseTimeout=1200);
    static String enc(const String&);
    void parseStatusLine(const String&,LyrionStatus&);
};
