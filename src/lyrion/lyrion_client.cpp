#include "lyrion_client.h"
#include <HTTPClient.h>
#include <WiFi.h>
#include <math.h>

bool LyrionClient::begin(const char*h,uint16_t p){host=h;port=p;return true;}

String LyrionClient::enc(const String&s){
    String o;const char*h="0123456789ABCDEF";
    for(size_t i=0;i<s.length();i++){uint8_t c=s[i];
        if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~')o+=char(c);
        else{o+='%';o+=h[c>>4];o+=h[c&15];}}
    return o;
}
String LyrionClient::dec(const String&s){
    String o;
    for(size_t i=0;i<s.length();i++){
        if(s[i]=='%'&&i+2<s.length()){
            auto hv=[](char c)->int{if(c>='0'&&c<='9')return c-'0';if(c>='A'&&c<='F')return c-'A'+10;if(c>='a'&&c<='f')return c-'a'+10;return -1;};
            int a=hv(s[i+1]),b=hv(s[i+2]);if(a>=0&&b>=0){o+=char((a<<4)|b);i+=2;continue;}
        }
        o+=(s[i]=='+'?' ':s[i]);
    } return o;
}

bool LyrionClient::request(const String&p,JsonArray cmd,JsonDocument&r,uint32_t connectTimeout,uint32_t responseTimeout){
    if(WiFi.status()!=WL_CONNECTED)return false;
    JsonDocument q;q["id"]=rid++;q["method"]="slim.request";
    JsonArray ps=q["params"].to<JsonArray>();ps.add(p);JsonArray a=ps.add<JsonArray>();
    for(JsonVariant v:cmd)a.add(v);
    String body;serializeJson(q,body);
    HTTPClient http;String url="http://"+host+":"+String(port)+"/jsonrpc.js";
    if(!http.begin(url))return false;http.setConnectTimeout(connectTimeout);http.setTimeout(responseTimeout);http.addHeader("Content-Type","application/json");
    int code=http.POST(body);if(code!=HTTP_CODE_OK){http.end();return false;}
    String data=http.getString();http.end();return !deserializeJson(r,data);
}
bool LyrionClient::command(const String&p,std::initializer_list<String>parts,JsonDocument&r){
    JsonDocument c;JsonArray a=c.to<JsonArray>();for(const auto&s:parts)a.add(s);return request(p,a,r);
}

bool LyrionClient::getPlayers(std::vector<LyrionPlayer>&out){
    JsonDocument r;if(!command("0",{"players","0","50"},r))return false;out.clear();
    for(JsonObject p:r["result"]["players_loop"].as<JsonArray>()){LyrionPlayer x;x.id=p["playerid"]|"";x.name=p["name"]|p["playername"]|"Player";x.connected=(p["connected"]|0)!=0;out.push_back(x);}return true;
}

bool LyrionClient::getStatus(const String&p,LyrionStatus&o){
    JsonDocument r;if(!command(p,{"status","-","1","tags:galdtJ4N"},r))return false;
    JsonObject x=r["result"];
    o.valid=!x.isNull();
    o.connected=(x["player_connected"]|0)!=0;
    o.duration=x["duration"]|0.0;
    o.elapsed=x["time"]|0.0;
    JsonVariant vol=x["mixer volume"];if(vol.isNull())vol=x["mixer%20volume"];o.volume=(int)lround(vol.as<float>());if(o.volume<0)o.volume=0;if(o.volume>100)o.volume=100;
    o.playlistIndex=x["playlist_cur_index"]|-1;
    o.playlistTracks=x["playlist_tracks"]|0;
    String m=x["mode"]|"";
    o.playing=m=="play";
    o.paused=m=="pause";
    JsonArray loop=x["playlist_loop"].as<JsonArray>();
    if(!loop.isNull() && loop.size()>0){
        JsonObject t=loop[0];
        o.title=dec(t["title"]|t["track"]|"");
        o.artist=dec(t["artist"]|"");
        o.album=dec(t["album"]|"");
        o.coverId=t["coverid"]|"";
        if(o.coverId.isEmpty()) o.coverId=t["artwork_track_id"]|"";
        if(!t["id"].isNull()) o.trackId=String(t["id"].as<long>());
        else if(!t["track_id"].isNull()) o.trackId=String(t["track_id"].as<long>());
    } else {
        o.title=dec(x["title"]|x["current_title"]|"");
        o.artist=dec(x["artist"]|"");
        o.album=dec(x["album"]|"");
        o.coverId=x["coverid"]|"";
        if(o.coverId.isEmpty()) o.coverId=x["artwork_track_id"]|"";
        if(!x["id"].isNull()) o.trackId=String(x["id"].as<long>());
        else if(!x["track_id"].isNull()) o.trackId=String(x["track_id"].as<long>());
    }
    return true;
}


static LyrionBrowseAction parseBrowseAction(JsonVariantConst action, JsonVariantConst itemParams){
    LyrionBrowseAction out;
    if(action.isNull()) return out;
    JsonArrayConst cmd=action["cmd"].as<JsonArrayConst>();
    if(cmd.isNull() || cmd.size()==0) return out;
    for(JsonVariantConst v:cmd) out.parts.push_back(LyrionClient::dec(v.as<String>()));
    JsonObjectConst params=action["params"].as<JsonObjectConst>();
    String menuParam;
    if(!params.isNull()){
        for(JsonPairConst kv:params){
            String k=kv.key().c_str();
            JsonVariantConst v=kv.value();
            if(v.is<JsonObjectConst>() || v.is<JsonArrayConst>()) continue;
            String value=LyrionClient::dec(v.as<String>());
            if(k=="player" || k=="nextWindow") continue;
            if(k=="menu") menuParam="menu:"+value;
            else if(!value.isEmpty()) out.parts.push_back(k+":"+value);
        }
    }
    if(!menuParam.isEmpty()) out.parts.push_back(menuParam);
    if(!out.parts.empty() && out.parts[0].length()>0 && out.parts.size()>=2 && out.parts[0].length()>0){
        bool isItems=false;
        for(size_t i=0;i<out.parts.size();i++) if(out.parts[i]=="items") isItems=true;
        if(isItems && out.parts.size()==3 && out.parts.back().startsWith("menu:")){
            String menu=out.parts.back();out.parts.pop_back();out.parts.push_back("0");out.parts.push_back("25000");out.parts.push_back(menu);
        }
    }
    const bool wantsItemParams=!action["itemsParams"].isNull();
    if(wantsItemParams && !itemParams.isNull()) {
        JsonObjectConst ip=itemParams.as<JsonObjectConst>();
        for(JsonPairConst kv:ip){
            String k=kv.key().c_str();
            if(k.startsWith("_")) continue;
            JsonVariantConst v=kv.value();
            if(v.is<JsonObjectConst>() || v.is<JsonArrayConst>()) continue;
            String value=v.as<String>();
            if(!value.isEmpty()) out.parts.push_back(k+":"+LyrionClient::dec(value));
        }
    }
    out.valid=true;
    return out;
}

bool LyrionClient::browse(const String&p,const std::vector<String>&parts,LyrionBrowsePage&out){
    if(parts.empty()) return false;
    JsonDocument r;
    JsonDocument c;JsonArray a=c.to<JsonArray>();for(const String&s:parts)a.add(s);
    // Application browsing (especially Spotty) can legitimately take longer than control commands.
    if(!request(p,a,r,1200,5000)){
        delay(40);
        JsonDocument retry;
        if(!request(p,a,retry,1200,5000)) return false;
        r=retry;
    }
    JsonObject result=r["result"].as<JsonObject>();
    if(result.isNull()) return false;
    out=LyrionBrowsePage{};
    out.title=dec(result["title"].as<String>());
    out.basePlay=parseBrowseAction(result["base"]["actions"]["play"],JsonVariantConst());
    for(JsonObject item:result["item_loop"].as<JsonArray>()) {
        LyrionBrowseItem x;
        x.id=dec(item["id"].as<String>());
        x.text=dec(item["text"].as<String>());
        if(x.text.isEmpty()) x.text=dec(item["name"].as<String>());
        x.type=dec(item["type"].as<String>());
        x.icon=dec(item["icon-id"].as<String>());
        JsonVariantConst params=item["params"];
        JsonObjectConst actions=item["actions"].as<JsonObjectConst>();
        x.go=parseBrowseAction(actions["go"],params);
        if(!x.go.valid) x.go=parseBrowseAction(actions["goAction"],params);
        x.play=parseBrowseAction(actions["play"],params);
        if(!x.play.valid) x.play=parseBrowseAction(actions["playAction"],params);
        if(!x.play.valid) x.play=parseBrowseAction(actions["addAction"],params);
        x.back=!actions["back"].isNull();
        if(!item["input"].isNull()) {
            int n=item["input"].as<int>();
            if(n<=0) n=3;
            x.inputChars=(uint8_t)constrain(n,1,32);
        }
        if(!x.play.valid && out.basePlay.valid) {
            x.play=parseBrowseAction(result["base"]["actions"]["play"],params);
            if(x.play.valid && !x.play.parts.empty() && !x.play.parts.back().startsWith("item_id:") && !x.id.isEmpty()) x.play.parts.push_back("item_id:"+x.id);
        }
        out.items.push_back(x);
    }
    return true;
}

bool LyrionClient::getMyApps(const String&p,std::vector<LyrionBrowseItem>&out){
    LyrionBrowsePage page;
    if(!browse(p,{"myapps","items","0","1000","menu:1"},page)) return false;
    out=page.items;
    return true;
}

static String lowerCopy(String s){ s.toLowerCase(); return s; }
static bool hasRadioWord(const String&s){ String v=lowerCopy(s); return v.indexOf("radio")>=0 || v.indexOf("radio")>=0; }
static bool sameBrowseItem(const std::vector<LyrionBrowseItem>&out,const String&text,const String&id){
    for(const auto&x:out) if((!id.isEmpty() && x.id==id) || (!text.isEmpty() && x.text==text)) return true;
    return false;
}
static void collectRadioMenuItems(JsonVariantConst v,std::vector<LyrionBrowseItem>&out){
    if(v.is<JsonObjectConst>()){
        JsonObjectConst o=v.as<JsonObjectConst>();
        if(!o["text"].isNull() && !o["actions"].isNull()){
            String text=LyrionClient::dec(o["text"].as<String>());
            String id=LyrionClient::dec(o["id"].as<String>());
            String type=LyrionClient::dec(o["type"].as<String>());
            if(hasRadioWord(text)||hasRadioWord(id)||hasRadioWord(type)){
                LyrionBrowseItem x;x.id=id;x.text=text;x.type=type;x.icon=LyrionClient::dec(o["icon-id"].as<String>());
                JsonVariantConst params=o["params"];
                JsonObjectConst actions=o["actions"].as<JsonObjectConst>();
                x.go=parseBrowseAction(actions["go"],params);
                if(!x.go.valid)x.go=parseBrowseAction(actions["goAction"],params);
                x.play=parseBrowseAction(actions["play"],params);
                if(!x.play.valid)x.play=parseBrowseAction(actions["playAction"],params);
                x.back=!actions["back"].isNull();
                if(!sameBrowseItem(out,x.text,x.id))out.push_back(x);
            }
        }
        for(JsonPairConst kv:o) collectRadioMenuItems(kv.value(),out);
    } else if(v.is<JsonArrayConst>()){
        for(JsonVariantConst x:v.as<JsonArrayConst>()) collectRadioMenuItems(x,out);
    }
}

static void collectFavoriteItems(JsonVariantConst v,std::vector<LyrionBrowseItem>&out){
    if(v.is<JsonObjectConst>()){
        JsonObjectConst o=v.as<JsonObjectConst>();
        if(!o["id"].isNull() && (!o["name"].isNull() || !o["title"].isNull())){
            LyrionBrowseItem x;
            x.id=LyrionClient::dec(o["id"].as<String>());
            x.text=LyrionClient::dec(o["name"].as<String>());
            if(x.text.isEmpty()) x.text=LyrionClient::dec(o["title"].as<String>());
            x.type=LyrionClient::dec(o["type"].as<String>());
            x.icon=LyrionClient::dec(o["icon"].as<String>());
            const int hasItems=o["hasitems"]|0;
            if(!x.id.isEmpty() && !x.text.isEmpty() && !sameBrowseItem(out,x.text,x.id)){
                x.play.valid=true;
                x.play.parts={"favorites","playlist","play","item_id:"+x.id};
                if(hasItems>0){
                    // Folder: retain navigation capability; leaf favorites are shown directly in the radio page.
                    x.go.valid=true;
                    x.go.parts={"favorites","items","0","250","item_id:"+x.id};
                } else {
                    out.push_back(x);
                }
            }
        }
        for(JsonPairConst kv:o) collectFavoriteItems(kv.value(),out);
    } else if(v.is<JsonArrayConst>()){
        for(JsonVariantConst x:v.as<JsonArrayConst>()) collectFavoriteItems(x,out);
    }
}

bool LyrionClient::getRadios(std::vector<LyrionBrowseItem>&out){
    out.clear();
    const String player=subPlayer.isEmpty()?String("0"):subPlayer;

    // Preferred: ask LMS for the actual player menu. This is what worked with the
    // real radio/app setup and keeps plugin-provided radio entries visible.
    JsonDocument r;
    JsonArray menuCmd=r.to<JsonArray>();
    menuCmd.add("menu");menuCmd.add("0");menuCmd.add("100000");menuCmd.add("direct:1");
    JsonDocument response;
    if(request(player,menuCmd,response,1200,5000)){
        collectRadioMenuItems(response["result"],out);
        Serial.printf("[RADIO] menu items=%u player=%s\n",(unsigned)out.size(),player.c_str());
        for(const auto&x:out) Serial.printf("[RADIO] menu=%s id=%s go=%d play=%d\n",x.text.c_str(),x.id.c_str(),x.go.valid,x.play.valid);
        if(!out.empty()) return true;
    }

    // Fallback for installations exposing the legacy radios query.
    JsonDocument legacy;
    if(command(player,{"radios","0","250"},legacy)){
        for(JsonObject item:legacy["result"]["radios_loop"].as<JsonArray>()){
            LyrionBrowseItem x;
            String raw=item["cmd"].as<String>();
            x.id=dec(raw);
            x.text=dec(item["name"].as<String>());
            if(x.text.isEmpty()) x.text=x.id;
            x.type=dec(item["type"].as<String>());
            x.icon=dec(item["icon"].as<String>());
            if(!raw.isEmpty()){x.go.valid=true;x.go.parts={raw,"items","0","250","menu:"+raw};}
            if(!sameBrowseItem(out,x.text,x.id)) out.push_back(x);
        }
        Serial.printf("[RADIO] legacy items=%u player=%s\n",(unsigned)out.size(),player.c_str());
    }
    return !out.empty();
}

bool LyrionClient::getFavorites(std::vector<LyrionBrowseItem>&out){
    out.clear();
    JsonDocument r;
    if(command("0", {"favorites","items","0","500","feedMode:1","want_url:1"}, r)){
        collectFavoriteItems(r["result"],out);
        Serial.printf("[RADIO] favorites feed=%u\n",(unsigned)out.size());
        if(!out.empty()) return true;
    }
    JsonDocument r2;
    if(!command("0", {"favorites","items","0","500","want_url:1"}, r2)) return false;
    collectFavoriteItems(r2["result"],out);
    Serial.printf("[RADIO] favorites flat=%u\n",(unsigned)out.size());
    return !out.empty();
}

static void addRadioTreeMatches(LyrionClient&client,const String&player,const std::vector<LyrionBrowseItem>&items,const String&needle,std::vector<LyrionBrowseItem>&out,int depth){
    for(const auto&item:items){
        String text=item.text;String lower=text;lower.toLowerCase();
        if(!item.text.isEmpty() && (needle.isEmpty() || lower.indexOf(needle)>=0) && !sameBrowseItem(out,item.text,item.id)) out.push_back(item);
        if(depth>=2 || !item.go.valid) continue;
        LyrionBrowsePage page;
        if(client.browse(player,item.go.parts,page)) addRadioTreeMatches(client,player,page.items,needle,out,depth+1);
    }
}

bool LyrionClient::searchRadios(const String&q,std::vector<LyrionBrowseItem>&out){
    out.clear();
    String query=q;query.trim();
    const String player=subPlayer.isEmpty()?String("0"):subPlayer;
    if(query.isEmpty()) return getRadios(out);

    // Some radio plugins expose a direct radios search query.
    JsonDocument r;
    if(command(player,{"radios","0","500","search:"+enc(query)},r)){
        for(JsonObject item:r["result"]["radios_loop"].as<JsonArray>()){
            LyrionBrowseItem x;String raw=item["cmd"].as<String>();x.id=dec(raw);x.text=dec(item["name"].as<String>());if(x.text.isEmpty())x.text=x.id;x.type=dec(item["type"].as<String>());x.icon=dec(item["icon"].as<String>());if(!raw.isEmpty()){x.go.valid=true;x.go.parts={raw,"items","0","250","menu:"+raw};}
            if(!sameBrowseItem(out,x.text,x.id))out.push_back(x);
        }
        Serial.printf("[RADIO] direct search='%s' results=%u\n",query.c_str(),(unsigned)out.size());
        if(!out.empty()) return true;
    }

    // Fallback: search the actual LMS radio menu tree so plugin-specific radio
    // implementations work even when the legacy radios search is unavailable.
    std::vector<LyrionBrowseItem> roots;
    if(!getRadios(roots)) return false;
    String needle=query;needle.toLowerCase();
    addRadioTreeMatches(*this,player,roots,needle,out,0);
    Serial.printf("[RADIO] tree search='%s' results=%u\n",query.c_str(),(unsigned)out.size());
    return !out.empty();
}

bool LyrionClient::execute(const String&p,const std::vector<String>&parts){
    if(parts.empty()) return false;
    JsonDocument c;JsonArray a=c.to<JsonArray>();for(const String&s:parts)a.add(s);JsonDocument r;
    return request(p,a,r);
}

bool LyrionClient::search(const String&t,std::vector<LyrionArtist>&artists,std::vector<LyrionAlbum>&albums,std::vector<LyrionTrack>&tracks){
    JsonDocument r;if(!command("0",{"search","0","20","term:"+enc(t)},r))return false;
    artists.clear();albums.clear();tracks.clear();JsonObject x=r["result"];
    for(JsonObject a:x["artists_loop"].as<JsonArray>()){LyrionArtist z;z.id=a["artist_id"]|a["id"]|0;z.portraitId=String(a["portraitid"]|a["portrait_id"]|"");z.name=dec(a["artist"]|"");artists.push_back(z);}
    for(JsonObject a:x["albums_loop"].as<JsonArray>()){LyrionAlbum z;z.id=a["album_id"]|0;z.album=dec(a["album"]|a["albu"]|"");albums.push_back(z);}
    for(JsonObject t:x["tracks_loop"].as<JsonArray>()){LyrionTrack z;z.id=t["track_id"]|0;z.title=dec(t["track"]|"");tracks.push_back(z);}
    return true;
}

bool LyrionClient::getArtists(int start,int count,std::vector<LyrionArtist>&out,bool albumArtists){
    JsonDocument r;
    bool ok = albumArtists
        ? command("0", {"artists",String(start),String(count),"role_id:ALBUMARTIST","tags:4"}, r)
        : command("0", {"artists",String(start),String(count),"tags:4"}, r);
    if(!ok)return false;
    out.clear();
    for(JsonObject a:r["result"]["artists_loop"].as<JsonArray>()){
        LyrionArtist z;
        z.id=a["id"]|a["artist_id"]|0;
        z.portraitId=String(a["portraitid"]|a["portrait_id"]|"");
        z.name=dec(a["artist"]|a["name"]|"");
        if(z.id!=0 || !z.name.isEmpty()){
            Serial.printf("[ART] id=%d portrait=%s name=%s\n",z.id,z.portraitId.c_str(),z.name.c_str());
            out.push_back(z);
        }
    }
    return true;
}

bool LyrionClient::getAlbums(int start,int count,std::vector<LyrionAlbum>&out){
    JsonDocument r;if(!command("0",{"albums",String(start),String(count),"tags:layj4"},r))return false;out.clear();
    for(JsonObject a:r["result"]["albums_loop"].as<JsonArray>()){LyrionAlbum z;z.id=a["id"]|0;z.album=dec(a["album"]|"");z.artist=dec(a["artist"]|"");z.year=a["year"]|a["y"]|0;z.artworkTrackId=String(a["artwork_track_id"]|a["j"]|"");z.coverId=a["coverid"]|"";if(z.coverId.isEmpty()&&!z.artworkTrackId.isEmpty())z.coverId=z.artworkTrackId;out.push_back(z);}return true;
}

bool LyrionClient::getAlbumsByArtist(int artistId,int start,int count,std::vector<LyrionAlbum>&out){
    JsonDocument r;
    if(!command("0", {"albums",String(start),String(count),"artist_id:"+String(artistId),"role_id:ALBUMARTIST","tags:layj4S","sort:yearalbum"}, r)) return false;
    out.clear();
    for(JsonObject a:r["result"]["albums_loop"].as<JsonArray>()){
        LyrionAlbum z;
        z.id=a["id"]|0;
        z.album=dec(a["album"]|"");
        z.artist=dec(a["artist"]|"");
        z.year=a["year"]|a["y"]|0;
        z.artworkTrackId=String(a["artwork_track_id"]|a["j"]|"");
        z.coverId=a["coverid"]|"";
        if(z.coverId.isEmpty()&&!z.artworkTrackId.isEmpty()) z.coverId=z.artworkTrackId;
        Serial.printf("[ALBUM] id=%d artwork=%s cover=%s album=%s\n",z.id,z.artworkTrackId.c_str(),z.coverId.c_str(),z.album.c_str());
        out.push_back(z);
    }
    return true;
}

bool LyrionClient::getAlbumTracks(int id,std::vector<LyrionTrack>&out){
    JsonDocument r;if(!command("0",{"titles","0","100","album_id:"+String(id),"sort:tracknum","tags:galKJte"},r))return false;out.clear();
    for(JsonObject t:r["result"]["titles_loop"].as<JsonArray>()){
        LyrionTrack z;
        z.id=t["id"]|0;
        z.title=dec(t["title"]|"");
        z.artist=dec(t["artist"]|"");
        z.album=dec(t["album"]|"");
        z.coverId=t["artwork_track_id"]|t["coverid"]|"";
        if(!t["tracknum"].isNull()) z.trackNum=t["tracknum"].as<int>();
        else if(!t["track"].isNull()) z.trackNum=t["track"].as<int>();
        else z.trackNum=0;
        z.duration=t["duration"]|0.0;
        z.albumId=id;
        out.push_back(z);
    }
    return true;
}

bool LyrionClient::playTrack(const String&p,int id){JsonDocument r;return command(p,{"playlistcontrol","cmd:load","track_id:"+String(id)},r);}
bool LyrionClient::addTrack(const String&p,int id){JsonDocument r;return command(p,{"playlistcontrol","cmd:add","track_id:"+String(id)},r);}
// Lyrion documents playlist insert as inserting immediately after the current song.
bool LyrionClient::insertTrack(const String&p,int id){JsonDocument r;return command(p,{"playlistcontrol","cmd:insert","track_id:"+String(id)},r);}
bool LyrionClient::playAlbum(const String&p,int id){
    JsonDocument r;
    const bool ok=command(p,{"playlistcontrol","cmd:load","album_id:"+String(id)},r);
    Serial.printf("[LMS] playAlbum player=%s album=%d ok=%d\n",p.c_str(),id,ok?1:0);
    if(ok){
        JsonVariant count=r["result"]["count"];
        if(!count.isNull()) Serial.printf("[LMS] playAlbum count=%d\n",count.as<int>());
    }
    return ok;
}
bool LyrionClient::addAlbum(const String&p,int id){JsonDocument r;return command(p,{"playlistcontrol","cmd:add","album_id:"+String(id)},r);}
bool LyrionClient::insertAlbum(const String&p,int id){JsonDocument r;return command(p,{"playlistcontrol","cmd:insert","album_id:"+String(id)},r);}
bool LyrionClient::playPause(const String&p,bool pause){JsonDocument r;return command(p,{pause?"pause":"play"},r);}
bool LyrionClient::next(const String&p){JsonDocument r;return command(p,{"playlist","index","+1"},r);}
bool LyrionClient::previous(const String&p){JsonDocument r;return command(p,{"playlist","index","-1"},r);}
bool LyrionClient::setVolume(const String&p,int v){
    JsonDocument r;
    return command(p,{"mixer","volume",String(constrain(v,0,100))},r);
}

bool LyrionClient::seek(const String&p,float seconds){
    if(!isfinite(seconds)) return false;
    if(seconds<0) seconds=0;
    JsonDocument r;
    return command(p,{"time",String(seconds,1)},r);
}

bool LyrionClient::startSubscription(const String&p,uint16_t cliPort){
    stopSubscription();
    // Keep the player even if connecting fails, so reconnectSubscription() can retry.
    subPlayer=p;
    if(WiFi.status()!=WL_CONNECTED) return false;
    subStatus=LyrionStatus{};
    subLineLen=0;
    if(!cli.connect(host.c_str(),cliPort)) return false;
    cli.print(subPlayer+" status - 1 tags:galdtJ4N subscribe:3\n");
    return true;
}

void LyrionClient::stopSubscription(){
    if(cli.connected()) cli.stop();
    subPlayer="";
    subLineLen=0;
}

bool LyrionClient::reconnectSubscription(){
    if(subPlayer.isEmpty()) return false;
    const String player=subPlayer;
    Serial.printf("[SUB] reconnect player=%s\n",player.c_str());
    return startSubscription(player,9090);
}

static bool fieldToken(const String& line, const char* key, String& value){
    const String wanted(key);
    int pos=0;
    while(pos < (int)line.length()){
        while(pos < (int)line.length() && line[pos]==' ') pos++;
        int end=line.indexOf(' ', pos);
        if(end<0) end=line.length();
        if(end>pos){
            // LMS CLI responses URL-encode both the colon separator (%3A) and values.
            // Decode the whole token first so both title:Foo and title%3AFoo work.
            const String token=LyrionClient::dec(line.substring(pos,end));
            const int colon=token.indexOf(':');
            if(colon>0 && token.substring(0,colon)==wanted){
                value=token.substring(colon+1);
                return true;
            }
        }
        pos=end+1;
    }
    value="";
    return false;
}
static bool fieldTokenInt(const String& line, const char* key, int& value){
    String v;
    if(!fieldToken(line,key,v)) return false;
    value=v.toInt();
    return true;
}
void LyrionClient::parseStatusLine(const String&line,LyrionStatus&o){
    const String rawPrefix=subPlayer+" status";
    const String encodedPrefix=enc(subPlayer)+" status";
    if(!line.startsWith(rawPrefix) && !line.startsWith(encodedPrefix)) return;
    o.valid=true;
    String v;
    if(fieldToken(line,"player_connected",v)) o.connected=(v=="1");
    if(fieldToken(line,"mode",v)){
        o.playing=(v=="play");
        o.paused=(v=="pause");
    }
    if(fieldToken(line,"title",v)) o.title=v;
    if(fieldToken(line,"current_title",v) && o.title.isEmpty()) o.title=v;
    if(fieldToken(line,"artist",v)) o.artist=v;
    if(fieldToken(line,"album",v)) o.album=v;
    if(fieldToken(line,"artwork_track_id",v)) o.coverId=v;
    else if(fieldToken(line,"coverid",v)) o.coverId=v;
    if(fieldToken(line,"time",v)) o.elapsed=v.toFloat();
    if(fieldToken(line,"duration",v)) o.duration=v.toFloat();
    int iv;
    if(fieldTokenInt(line,"mixer volume",iv)) o.volume=iv;
    if(fieldTokenInt(line,"playlist_cur_index",iv)) o.playlistIndex=iv;
    if(fieldTokenInt(line,"playlist_tracks",iv)) o.playlistTracks=iv;
    o.volume=constrain(o.volume,0,100);
}
bool LyrionClient::pollSubscription(LyrionStatus&o){
    if(!cli.connected()) return false;

    bool got=false;
    while(cli.available()){
        int ch=cli.read();
        if(ch<0) break;
        if(ch=='\r') continue;
        if(ch=='\n'){
            if(subLineLen==0) continue;
            subLine[subLineLen]='\0';
            String line(subLine);
            subLineLen=0;

            const String rawPrefix=subPlayer+" ";
            const String encPrefix=enc(subPlayer)+" ";
            const bool isPlayerLine=line.startsWith(rawPrefix)||line.startsWith(encPrefix);
            if(!isPlayerLine) continue;

            LyrionStatus parsed=subStatus;
            parseStatusLine(line,parsed);
            const bool isStatus=line.indexOf(" status")>=0 && (line.startsWith(subPlayer+" status") || line.startsWith(enc(subPlayer)+" status"));
            if(parsed.valid && isStatus){
                subStatus=parsed; o=subStatus; got=true;
                Serial.printf("[SUB] status title=%s artist=%s album=%s mode=%s time=%.1f dur=%.1f cover=%s track=%s\n",
                    subStatus.title.c_str(),subStatus.artist.c_str(),subStatus.album.c_str(),
                    subStatus.playing?"play":(subStatus.paused?"pause":"stop"),subStatus.elapsed,subStatus.duration,
                    subStatus.coverId.c_str(),subStatus.trackId.c_str());
                continue;
            }

            const String decodedLine=dec(line);
            const String newsongPrefix=subPlayer+" playlist newsong ";
            if(decodedLine.startsWith(newsongPrefix)){
                String rest=decodedLine.substring(newsongPrefix.length());
                int sp=rest.indexOf(' ');
                String newTitle=(sp>=0)?rest.substring(0,sp):rest;
                String idx=(sp>=0)?rest.substring(sp+1):"";
                if(!newTitle.isEmpty()) subStatus.title=newTitle;
                if(!idx.isEmpty()) subStatus.playlistIndex=idx.toInt();
                subStatus.valid=true; subStatus.playing=true; subStatus.paused=false;
                o=subStatus; got=true;
                Serial.printf("[SUB] newsong title=%s index=%d\n",subStatus.title.c_str(),subStatus.playlistIndex);
                continue;
            }
            if(decodedLine==subPlayer+" playlist stop"){
                subStatus.valid=true;subStatus.playing=false;subStatus.paused=false;o=subStatus;got=true;continue;
            }
            if(decodedLine.startsWith(subPlayer+" playlist pause ")){
                int paused=decodedLine.substring((subPlayer+" playlist pause ").length()).toInt();
                subStatus.valid=true;subStatus.playing=paused==0;subStatus.paused=paused!=0;o=subStatus;got=true;continue;
            }
            continue;
        }
        if(subLineLen < sizeof(subLine)-1) subLine[subLineLen++]=(char)ch;
        else subLineLen=0;
    }
    return got;
}

String LyrionClient::coverUrl(const String&id)const{return id.isEmpty()?"":"http://"+host+":"+String(port)+"/music/"+enc(id)+"/cover_180xX.jpg";}
String LyrionClient::currentCoverUrl(const String&p)const{return "http://"+host+":"+String(port)+"/music/current/cover_180xX.jpg?player="+enc(p);}
String LyrionClient::artistPortraitUrl(const String& portraitId)const{return portraitId.isEmpty()?"":"http://"+host+":"+String(port)+"/contributor/"+portraitId+"/image";}
