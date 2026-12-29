#include "ui.h"
#include <HTTPClient.h>
#include <JPEGDEC.h>
#include <PNGdec.h>
#include <math.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <vector>
#include "fonts/liberation_sans_16.h"

static LyrionClient*C=nullptr;static String pid,pname;
static lv_obj_t*header=nullptr,*content=nullptr,*nowTitle=nullptr,*nowArtist=nullptr,*nowAlbum=nullptr,*nowProgress=nullptr,*nowVol=nullptr,*nowVolValue=nullptr,*nowImage=nullptr,*nowTime=nullptr,*nowPlayButton=nullptr,*albumImage=nullptr,*albumCoverPlaceholder=nullptr;
static std::vector<LyrionArtist> albumArtists;static std::vector<LyrionAlbum> albums;static std::vector<LyrionTrack> tracks;
static std::vector<uint16_t*> gridBufs;static std::vector<lv_image_dsc_t*> gridDscs;
static uint16_t* currentCoverBuf=nullptr;static uint16_t* albumCoverBuf=nullptr;
static uint16_t* decodeTarget=nullptr;
static int decodeTargetW=0,decodeTargetH=0;
static int decodeScale=1;
static uint16_t* pngLineBuf=nullptr;
static int pngLinePixels=0;
static JPEGDEC jpegDecoder;
static PNG pngDecoder;
static lv_image_dsc_t currentCoverDsc{};static lv_image_dsc_t albumCoverDsc{};
static String displayedCover;static String requestedCurrentCover;static String failedCurrentCover;static String displayedAlbumCover;
static Preferences prefs;
static LyrionStatus latestStatus;
static bool haveLatestStatus=false;
static uint32_t latestStatusMillis=0;
static uint32_t pageGeneration=1;

enum ScreenKind : uint8_t { SCREEN_HOME=0, SCREEN_PLAYERS, SCREEN_ALBUM_ARTISTS, SCREEN_ALBUM_GRID, SCREEN_ALBUM, SCREEN_SEARCH, SCREEN_SEARCH_RESULTS, SCREEN_NOW, SCREEN_APPS, SCREEN_RADIOS, SCREEN_FAVORITES, SCREEN_BROWSE };
struct NavState { ScreenKind kind=SCREEN_HOME; int id=0; String name; std::vector<String> command; };
static NavState currentScreen;
static std::vector<NavState> navStack;
static std::vector<LyrionArtist> searchArtists;
static std::vector<LyrionAlbum> searchAlbums;
static std::vector<LyrionTrack> searchTracks;
enum SearchMode : uint8_t { SEARCH_ARTISTS=0, SEARCH_ALBUMS=1, SEARCH_TITLES=2 };
static SearchMode searchMode=SEARCH_ALBUMS;
static std::vector<LyrionBrowseItem> browseItems;
static std::vector<LyrionBrowseItem> radioSearchItems;
static String radioSearchQuery;
static LyrionBrowseAction pendingBrowseInputAction;
static bool pendingBrowseInputIsGo=false;
static String pendingBrowseInputTitle;

// Cover loading is done off the LVGL/UI task. The UI thread only attaches completed RGB565 buffers.
enum CoverJobType : uint8_t { COVER_JOB_NONE=0, COVER_JOB_NOW=1, COVER_JOB_ALBUM=2, COVER_JOB_GRID=3 };
struct CoverJob {
    uint8_t type=COVER_JOB_NONE;
    uint32_t generation=0;
    uintptr_t target=0;
    uint16_t size=0;
    char key[96]{};
    char url[320]{};
};
struct CoverResult {
    uint8_t type=COVER_JOB_NONE;
    uint32_t generation=0;
    uintptr_t target=0;
    uint16_t size=0;
    char key[96]{};
    uint16_t width=0,height=0;
    uint16_t*buf=nullptr;
    bool ok=false;
};
struct GridPending { uint32_t generation=0; lv_obj_t*container=nullptr; lv_obj_t*tile=nullptr; String key,url; };
static QueueHandle_t coverJobQueue=nullptr,coverResultQueue=nullptr;
static TaskHandle_t coverTask=nullptr;
static bool coverInFlight=false;
static bool albumJobPending=false;
static bool userSeeking=false;

enum ControlJobType : uint8_t {
    CONTROL_VOLUME=1,
    CONTROL_SEEK=2,
    CONTROL_PLAY_PAUSE=3,
    CONTROL_NEXT=4,
    CONTROL_PREVIOUS=5,
    CONTROL_ALBUM_LOAD=6,
    CONTROL_ALBUM_ADD=7,
    CONTROL_ALBUM_INSERT=8,
    CONTROL_TRACK_LOAD=9,
    CONTROL_TRACK_ADD=10,
    CONTROL_TRACK_INSERT=11,
    CONTROL_BROWSE_EXEC=12
};
struct ControlJob {
    uint8_t type=0;
    int value=0;
    int albumId=0;
    float seconds=0;
    bool pause=false;
    uint8_t commandCount=0;
    char commandParts[8][96]{};
    char player[64]{};
};
static QueueHandle_t controlQueue=nullptr;
static TaskHandle_t controlTask=nullptr;

static CoverJob pendingAlbumJob{};
static std::vector<GridPending> gridPending;
static int artistLoadStart=0;
static bool artistMore=true;
static bool artistLoadBusy=false;
static int albumLoadStart=0;
static bool albumMore=true;
static bool albumLoadBusy=false;
static int albumGridArtistId=0;

static void clear();
static void freeGrid();
static void showAlbum(int id);static void albumGridPage(int,const String&);static void trackActions(int);static void albumActions(int,const String&);static void closeModal(lv_event_t*);
static void home(lv_event_t*);static void players(lv_event_t*);static void albumsPage(lv_event_t*);static void searchPage(lv_event_t*);static void nowPage(lv_event_t*);
static void appsPage(lv_event_t*);static void radiosPage(lv_event_t*);static void favoritesPage(lv_event_t*);static void browsePage(const String&,const std::vector<String>&);
static void renderRadioSearchResults();
static void renderState(const NavState&);static void resetHome();static void pushState(const NavState&);static void showAlbumState(int id);static bool gridItemNearViewport(const GridPending&);
static String albumArtworkKey(const LyrionAlbum&);


static void freeCurrentCover(){
    if(nowImage){lv_obj_del(nowImage);nowImage=nullptr;}
    if(currentCoverBuf){free(currentCoverBuf);currentCoverBuf=nullptr;}
    displayedCover="";
}
static void freeAlbumCover(){
    if(albumImage){lv_obj_del(albumImage);albumImage=nullptr;}
    if(albumCoverBuf){free(albumCoverBuf);albumCoverBuf=nullptr;}
    displayedAlbumCover="";
}

static void freeGrid(){
    for(auto*p:gridBufs) if(p) free(p);
    for(auto*d:gridDscs) if(d) delete d;
    gridBufs.clear();
    gridDscs.clear();
    gridPending.clear();
}

static void clear(){
    pageGeneration++;
    userSeeking=false;
    freeGrid();
    albumJobPending=false;
    pendingAlbumJob=CoverJob{};
    requestedCurrentCover="";failedCurrentCover="";
    lv_obj_clean(content);
    if(currentCoverBuf){free(currentCoverBuf);currentCoverBuf=nullptr;}
    if(albumCoverBuf){free(albumCoverBuf);albumCoverBuf=nullptr;}
    nowTitle=nowArtist=nowAlbum=nowProgress=nowVol=nowVolValue=nowImage=nowTime=nowPlayButton=albumImage=albumCoverPlaceholder=nullptr;
    displayedCover="";displayedAlbumCover="";
}
static bool isIconText(const String&t){
    return t==LV_SYMBOL_LEFT||t==LV_SYMBOL_PLAY||t==LV_SYMBOL_PAUSE||t==LV_SYMBOL_NEXT||
           t==LV_SYMBOL_PREV||t==LV_SYMBOL_VOLUME_MID||t==LV_SYMBOL_HOME;
}
static lv_obj_t* B(lv_obj_t*p,const String&t,int w=140,int h=52){
    lv_obj_t*b=lv_button_create(p);lv_obj_set_size(b,w,h);lv_obj_t*l=lv_label_create(b);
    lv_label_set_text(l,t.c_str());
    lv_obj_set_style_text_font(l,isIconText(t)?&lv_font_montserrat_14:&lyrion_liberation_sans_16,0);
    lv_obj_set_style_text_color(l,lv_color_white(),0);
    lv_obj_set_style_border_width(b,0,0);
    lv_obj_center(l);return b;
}
static lv_obj_t* listBox(lv_obj_t*parent,int h){
    lv_obj_t*box=lv_obj_create(parent);
    lv_obj_set_size(box,455,h);
    lv_obj_align(box,LV_ALIGN_BOTTOM_MID,0,0);
    lv_obj_set_scrollable(box,true);
    lv_obj_set_scrollbar_mode(box,LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(box,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(box,5,0);
    lv_obj_set_style_pad_row(box,5,0);
    lv_obj_set_style_bg_color(box,lv_color_hex(0x101216),0);
    lv_obj_set_style_bg_opa(box,LV_OPA_COVER,0);
    lv_obj_set_style_border_width(box,0,0);
    lv_obj_set_style_radius(box,0,0);
    lv_obj_set_style_text_color(box,lv_color_white(),0);
    return box;
}
static lv_obj_t* listButton(lv_obj_t*list,const String&t,int h=50){
    lv_obj_t*b=B(list,t,435,h);
    lv_obj_set_style_border_width(b,0,0);
    return b;
}
static lv_obj_t* listText(lv_obj_t*list,const String&t){
    lv_obj_t*l=lv_label_create(list);
    lv_label_set_text(l,t.c_str());
    lv_obj_set_width(l,435);
    lv_obj_set_style_text_color(l,lv_color_white(),0);
    return l;
}
static void back(lv_event_t*){ if(navStack.empty()){ if(currentScreen.kind==SCREEN_HOME) return; resetHome(); return; } currentScreen=navStack.back(); navStack.pop_back(); renderState(currentScreen); }
static void homeDirect(lv_event_t*){ resetHome(); }
static void head(const char*t){
    lv_obj_clean(header);
    lv_obj_t*b=B(header,LV_SYMBOL_LEFT,52,48);lv_obj_align(b,LV_ALIGN_LEFT_MID,5,0);
    lv_obj_t*bl=lv_obj_get_child(b,0);if(bl){lv_obj_set_style_text_font(bl,&lv_font_montserrat_14,0);lv_obj_set_style_text_align(bl,LV_TEXT_ALIGN_CENTER,0);}
    lv_obj_add_event_cb(b,back,LV_EVENT_CLICKED,nullptr);
    lv_obj_t*h=B(header,LV_SYMBOL_HOME,52,48);lv_obj_align(h,LV_ALIGN_LEFT_MID,82,0);
    lv_obj_add_event_cb(h,homeDirect,LV_EVENT_CLICKED,nullptr);
    lv_obj_t*l=lv_label_create(header);lv_label_set_text(l,t);lv_obj_set_style_text_color(l,lv_color_white(),0);lv_obj_align(l,LV_ALIGN_CENTER,28,0);
}

static void* allocBuf(size_t bytes){
    void*p=heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!p)p=heap_caps_malloc(bytes,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    return p;
}

// Stream sink used with HTTPClient::writeToStream(). This avoids making a second copy via getString().
class CoverBufferStream : public Stream {
public:
    CoverBufferStream(uint8_t*b,size_t c):buf(b),cap(c){}
    size_t write(uint8_t b) override { return write(&b,1); }
    size_t write(const uint8_t*b,size_t n) override {
        if(!buf||pos>=cap)return 0;
        size_t room=cap-pos; if(n>room)n=room;
        memcpy(buf+pos,b,n);pos+=n;return n;
    }
    int available() override { return 0; }
    int read() override { return -1; }
    int peek() override { return -1; }
    void flush() override {}
    size_t size() const { return pos; }
private:
    uint8_t*buf=nullptr;size_t cap=0,pos=0;
};

static int jpegDrawToBuffer(JPEGDRAW*pDraw){
    if(!decodeTarget||decodeTargetW<=0||decodeTargetH<=0||!pDraw||!pDraw->pPixels)return 0;
    for(int yy=0;yy<pDraw->iHeight;yy++){
        const int dy=pDraw->y+yy;
        if(dy<0||dy>=decodeTargetH)continue;
        for(int xx=0;xx<pDraw->iWidth;xx++){
            const int dx=pDraw->x+xx;
            if(dx>=0&&dx<decodeTargetW)decodeTarget[dy*decodeTargetW+dx]=pDraw->pPixels[yy*pDraw->iWidth+xx];
        }
    }
    return 1;
}
static int pngDrawToBuffer(PNGDRAW*pDraw){
    if(!decodeTarget||decodeTargetW<=0||decodeTargetH<=0||!pDraw||!pngLineBuf)return 0;
    if((pDraw->y%decodeScale)!=0)return 1;
    if(pDraw->iWidth>pngLinePixels)return 0;
    const int dy=pDraw->y/decodeScale;
    if(dy<0||dy>=decodeTargetH)return 1;
    pngDecoder.getLineAsRGB565(pDraw,pngLineBuf,PNG_RGB565_LITTLE_ENDIAN,0xffffffff);
    for(int x=0;x<pDraw->iWidth;x+=decodeScale){
        const int dx=x/decodeScale;
        if(dx>=0&&dx<decodeTargetW)decodeTarget[dy*decodeTargetW+dx]=pngLineBuf[x];
    }
    return 1;
}
static uint8_t chooseScale(int srcW, int srcH, uint16_t target){
    const int maxDim = max(srcW, srcH);
    if(target == 0 || maxDim <= (int)target) return 1;
    if(maxDim > (int)target * 4) return 8;
    if(maxDim > (int)target * 2) return 4;
    return 2;
}
static int jpegScaleOption(uint8_t scale){
    if(scale==2)return JPEG_SCALE_HALF;
    if(scale==4)return JPEG_SCALE_QUARTER;
    if(scale==8)return JPEG_SCALE_EIGHTH;
    return 0;
}
static bool decodeJpeg(uint8_t*data,size_t len,uint16_t target,uint16_t*&outBuf,uint16_t&outW,uint16_t&outH){
    if(!jpegDecoder.openRAM(data,(int)len,jpegDrawToBuffer)){
        Serial.printf("[COVER] JPEGDEC open FAIL err=%d\\n",jpegDecoder.getLastError());return false;
    }
    const int srcW=jpegDecoder.getWidth(),srcH=jpegDecoder.getHeight();
    const uint8_t scale=chooseScale(srcW,srcH,target);
    const uint16_t scaledW=(uint16_t)((srcW+scale-1)/scale),scaledH=(uint16_t)((srcH+scale-1)/scale);
    outBuf=(uint16_t*)allocBuf((size_t)scaledW*scaledH*2);
    if(!outBuf){jpegDecoder.close();Serial.println("[COVER] JPEG output alloc FAIL");return false;}
    memset(outBuf,0,(size_t)scaledW*scaledH*2);
    decodeTarget=outBuf;decodeTargetW=scaledW;decodeTargetH=scaledH;decodeScale=scale;
    Serial.printf("[COVER] JPEGDEC %ux%u scale=%u -> %ux%u type=%d\\n",srcW,srcH,scale,scaledW,scaledH,jpegDecoder.getJPEGType());
    const int ok=jpegDecoder.decode(0,0,jpegScaleOption(scale));
    const int err=jpegDecoder.getLastError();
    jpegDecoder.close();decodeTarget=nullptr;decodeTargetW=decodeTargetH=0;decodeScale=1;
    Serial.printf("[COVER] JPEGDEC decode=%d err=%d\\n",ok,err);
    if(!ok){free(outBuf);outBuf=nullptr;return false;}
    outW=scaledW;outH=scaledH;return true;
}
static uint16_t rgb565(uint8_t r,uint8_t g,uint8_t b){
    return (uint16_t)(((r>>3)<<11)|((g>>2)<<5)|(b>>3));
}

static bool convertPngBufferToRgb565(PNG& png,uint8_t*raw,uint16_t target,uint16_t*&outBuf,uint16_t&outW,uint16_t&outH){
    if(!raw||target==0)return false;
    const int w=png.getWidth(),h=png.getHeight();
    const int pixelType=png.getPixelType(),bpp=png.getBpp();
    const size_t rawBytes=(size_t)png.getBufferSize();
    if(w<=0||h<=0||rawBytes<(size_t)w*h) return false;
    const size_t pitch=rawBytes/(size_t)h;
    const uint8_t*pal=png.getPalette();
    const uint8_t scale=chooseScale(w,h,target);
    const uint16_t ow=(uint16_t)((w+scale-1)/scale), oh=(uint16_t)((h+scale-1)/scale);
    const size_t outBytes=(size_t)ow*oh*2;
    if(outBytes>rawBytes)return false;

    // Convert in-place into the unused tail of the decoded buffer first.
    // This avoids a second large allocation while ensuring that source rows
    // which have not been converted yet are never overwritten.
    const size_t outOffset=rawBytes-outBytes;
    for(int sy=h-1; sy>=0; --sy){
        const uint8_t*src=raw+(size_t)sy*pitch;
        const int dy=sy/(int)scale;
        uint8_t*dst=raw+outOffset+(size_t)dy*(size_t)ow*2;
        int dx=ow-1;
        for(int sx=w-1; sx>=0; sx-=(int)scale, --dx){
            uint8_t r=0,g=0,b=0;
            switch(pixelType){
                case PNG_PIXEL_TRUECOLOR_ALPHA: {
                    const uint8_t*q=src+(size_t)sx*4;
                    r=q[0];g=q[1];b=q[2];
                    break;
                }
                case PNG_PIXEL_TRUECOLOR: {
                    const uint8_t*q=src+(size_t)sx*3;
                    r=q[0];g=q[1];b=q[2];
                    break;
                }
                case PNG_PIXEL_GRAY_ALPHA: {
                    const uint8_t*q=src+(size_t)sx*2;
                    r=g=b=q[0];
                    break;
                }
                case PNG_PIXEL_GRAYSCALE: {
                    uint8_t c=0;
                    if(bpp==8)c=src[sx];
                    else if(bpp==4){const uint8_t q=src[sx>>1];c=(sx&1)?(q&0x0f)*17:(q>>4)*17;}
                    else if(bpp==2){const uint8_t q=src[sx>>2];c=(uint8_t)(((q>>((3-(sx&3))*2))&3)*85);}
                    else if(bpp==1){const uint8_t q=src[sx>>3];c=(q&(0x80>>(sx&7)))?255:0;}
                    r=g=b=c;
                    break;
                }
                case PNG_PIXEL_INDEXED: {
                    uint8_t idx=0;
                    if(bpp==8)idx=src[sx];
                    else if(bpp==4){const uint8_t q=src[sx>>1];idx=(sx&1)?(q&0x0f):(q>>4);}
                    else if(bpp==2){const uint8_t q=src[sx>>2];idx=(q>>((3-(sx&3))*2))&3;}
                    else if(bpp==1){const uint8_t q=src[sx>>3];idx=(q&(0x80>>(sx&7)))?1:0;}
                    if(pal){r=pal[idx*3];g=pal[idx*3+1];b=pal[idx*3+2];}
                    break;
                }
                default: break;
            }
            const uint16_t c=rgb565(r,g,b);
            dst[(size_t)dx*2]=uint8_t(c&0xff);
            dst[(size_t)dx*2+1]=uint8_t(c>>8);
        }
    }
    memmove(raw,raw+outOffset,outBytes);
    outBuf=(uint16_t*)raw;outW=ow;outH=oh;
    return true;
}

static bool decodePng(uint8_t*data,size_t len,uint16_t target,uint16_t*&outBuf,uint16_t&outW,uint16_t&outH){
    const int openRc=pngDecoder.openRAM(data,(int)len,nullptr);
    if(openRc!=PNG_SUCCESS){
        Serial.printf("[COVER] PNG open FAIL rc=%d err=%d size=%dx%d bpp=%d type=%d interlaced=%d\\n",
            openRc,pngDecoder.getLastError(),pngDecoder.getWidth(),pngDecoder.getHeight(),
            pngDecoder.getBpp(),pngDecoder.getPixelType(),pngDecoder.isInterlaced());
        return false;
    }
    const int srcW=pngDecoder.getWidth(),srcH=pngDecoder.getHeight();
    Serial.printf("[COVER] PNGdec source=%dx%d bpp=%d type=%d alpha=%d interlaced=%d raw=%d\\n",
        srcW,srcH,pngDecoder.getBpp(),pngDecoder.getPixelType(),pngDecoder.hasAlpha(),pngDecoder.isInterlaced(),pngDecoder.getBufferSize());
    if(srcW<=0||srcH<=0||srcW>320||srcH>320||pngDecoder.isInterlaced()){
        Serial.println("[COVER] PNG unsupported dimensions/interlacing");pngDecoder.close();return false;
    }
    const size_t rawBytes=(size_t)pngDecoder.getBufferSize();
    if(rawBytes==0||rawBytes>160*1024){
        Serial.printf("[COVER] PNG raw buffer too large: %u bytes\\n",(unsigned)rawBytes);
        pngDecoder.close();return false;
    }
    uint8_t*raw=(uint8_t*)allocBuf(rawBytes);
    if(!raw){pngDecoder.close();Serial.printf("[COVER] PNG raw alloc FAIL %u bytes\\n",(unsigned)rawBytes);return false;}
    pngDecoder.setBuffer(raw);
    const int ok=pngDecoder.decode(nullptr,0);
    const int err=pngDecoder.getLastError();
    Serial.printf("[COVER] PNGdec decode=%d err=%d\\n",ok,err);
    // PNGdec returns 0 (PNG_SUCCESS) when decoding succeeds.
    if(ok!=PNG_SUCCESS){pngDecoder.close();free(raw);return false;}
    const bool converted=convertPngBufferToRgb565(pngDecoder,raw,target,outBuf,outW,outH);
    pngDecoder.close();
    if(!converted){free(raw);outBuf=nullptr;Serial.println("[COVER] PNG RGB565 conversion FAIL");return false;}
    Serial.printf("[COVER] PNG RGB565 %dx%d scale target=%u\\n",outW,outH,target);
    return true;
}

static bool downloadAndDecode(const String&url,uint16_t target,uint16_t*&outBuf,uint16_t&outW,uint16_t&outH){
    outBuf=nullptr;outW=outH=0;const size_t maxBytes=1024*1024;
    HTTPClient h;if(!h.begin(url)){Serial.printf("[COVER] begin FAIL %s\\n",url.c_str());return false;}
    h.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);h.setConnectTimeout(800);h.setTimeout(2500);
    h.addHeader("Accept","image/png,image/jpeg,image/*;q=0.9,*/*;q=0.1");const char* keys[]={"Content-Type","Content-Length"};h.collectHeaders(keys,2);
    const int code=h.GET();const int declared=h.getSize();const String ct=h.header("Content-Type");
    Serial.printf("[COVER] HTTP=%d len=%d type=%s url=%s\\n",code,declared,ct.c_str(),url.c_str());
    if(code!=HTTP_CODE_OK){h.end();return false;} if(declared>0&&(size_t)declared>maxBytes){h.end();return false;}
    const size_t cap=declared>0?(size_t)declared:maxBytes;uint8_t*data=(uint8_t*)allocBuf(cap);
    if(!data){h.end();return false;} CoverBufferStream sink(data,cap);const int written=h.writeToStream(&sink);h.end();const size_t got=sink.size();
    Serial.printf("[COVER] body=%u declared=%d writeResult=%d\\n",(unsigned)got,declared,written);
    if(written<0||got<8||got>cap||(declared>0&&got!=(size_t)declared)||(declared<0&&got==cap)){free(data);return false;}
    const bool isPng=got>=8&&data[0]==0x89&&data[1]==0x50&&data[2]==0x4E&&data[3]==0x47&&data[4]==0x0D&&data[5]==0x0A&&data[6]==0x1A&&data[7]==0x0A;
    const bool isJpeg=got>=2&&data[0]==0xFF&&data[1]==0xD8;bool ok=false;
    if(isPng){Serial.println("[COVER] format=PNG");ok=decodePng(data,got,target,outBuf,outW,outH);}
    else if(isJpeg){Serial.println("[COVER] format=JPEG");ok=decodeJpeg(data,got,target,outBuf,outW,outH);}
    else Serial.printf("[COVER] unknown signature %02X %02X %02X %02X\\n",data[0],data[1],data[2],data[3]);
    free(data);return ok;
}

static bool enqueueJob(const CoverJob&job){
    if(!coverJobQueue)return false;
    if(xQueueSend(coverJobQueue,&job,0)!=pdTRUE)return false;
    coverInFlight=true;return true;
}
static bool jobString(char*dst,size_t cap,const String&s){
    if(!dst||cap<2)return false;
    size_t n=min(s.length(),cap-1);memcpy(dst,s.c_str(),n);dst[n]='\0';return n<s.length();
}

static void scheduleNextCoverJob(){
    if(coverInFlight||!coverJobQueue)return;

    if(nowTitle && !requestedCurrentCover.isEmpty() && requestedCurrentCover!=displayedCover && requestedCurrentCover!=failedCurrentCover){
        CoverJob j; j.type=COVER_JOB_NOW;j.generation=pageGeneration;j.target=0;j.size=180;
        jobString(j.key,sizeof(j.key),requestedCurrentCover);
        // Prefer the track-id artwork URL. LMS documents this as the canonical
        // cover-art endpoint; fall back to the current-player endpoint only
        // when no artwork/track id was supplied by the status subscription.
        const String coverId=latestStatus.coverId;
        // Prefer the canonical current-player endpoint here. It also handles
        // streams/remote items where a coverid is not a normal database track id.
        // A track/cover id remains useful as a fallback.
        const String primaryUrl=C->currentCoverUrl(pid);
        const String fallbackUrl=coverId.isEmpty()?String(""):C->coverUrl(coverId);
        const String url=primaryUrl;
        Serial.printf("[COVER] NOW key=%s coverId=%s url=%s fallback=%s\n",j.key,coverId.c_str(),url.c_str(),fallbackUrl.c_str());
        jobString(j.url,sizeof(j.url),url);
        enqueueJob(j);return;
    }
    if(albumJobPending){
        CoverJob j=pendingAlbumJob;
        albumJobPending=false;
        enqueueJob(j);return;
    }
    int chosen=-1;
    for(int i=0;i<(int)gridPending.size();i++){
        const GridPending&g=gridPending[i];
        if(g.generation==pageGeneration && g.container && g.tile && !g.key.isEmpty() && gridItemNearViewport(g)){ chosen=i; break; }
    }
    if(chosen>=0){
        GridPending g=gridPending[chosen];gridPending.erase(gridPending.begin()+chosen);
        CoverJob j;j.type=COVER_JOB_GRID;j.generation=g.generation;j.target=(uintptr_t)g.tile;j.size=105;
        jobString(j.key,sizeof(j.key),g.key);jobString(j.url,sizeof(j.url),g.url);
        enqueueJob(j);return;
    }
}

static void coverWorker(void*){
    CoverJob job;
    for(;;){
        if(xQueueReceive(coverJobQueue,&job,pdMS_TO_TICKS(250))!=pdTRUE) continue;
        CoverResult r;
        r.type=job.type;
        r.generation=job.generation;
        r.target=job.target;
        r.size=job.size;
        strncpy(r.key,job.key,sizeof(r.key)-1);
        r.key[sizeof(r.key)-1]='\0';
        r.ok=downloadAndDecode(String(job.url),job.size,r.buf,r.width,r.height);
        if(xQueueSend(coverResultQueue,&r,portMAX_DELAY)!=pdTRUE){
            if(r.buf) free(r.buf);
        }
    }
}

static void controlWorker(void*){
    ControlJob job;
    for(;;){
        if(xQueueReceive(controlQueue,&job,pdMS_TO_TICKS(250))!=pdTRUE) continue;
        bool ok=false;
        Serial.printf("[CONTROL] exec type=%u album=%d player=%s\n",job.type,job.albumId,job.player);
        switch(job.type){
            case CONTROL_VOLUME: ok=C->setVolume(String(job.player),job.value); break;
            case CONTROL_SEEK: ok=C->seek(String(job.player),job.seconds); break;
            case CONTROL_PLAY_PAUSE: ok=C->playPause(String(job.player),job.pause); break;
            case CONTROL_NEXT: ok=C->next(String(job.player)); break;
            case CONTROL_PREVIOUS: ok=C->previous(String(job.player)); break;
            case CONTROL_ALBUM_LOAD: ok=C->playAlbum(String(job.player),job.albumId); break;
            case CONTROL_ALBUM_ADD: ok=C->addAlbum(String(job.player),job.albumId); break;
            case CONTROL_ALBUM_INSERT: ok=C->insertAlbum(String(job.player),job.albumId); break;
            case CONTROL_TRACK_LOAD: ok=C->playTrack(String(job.player),job.albumId); break;
            case CONTROL_TRACK_ADD: ok=C->addTrack(String(job.player),job.albumId); break;
            case CONTROL_TRACK_INSERT: ok=C->insertTrack(String(job.player),job.albumId); break;
            case CONTROL_BROWSE_EXEC: { std::vector<String> parts; for(uint8_t i=0;i<job.commandCount && i<8;i++) parts.push_back(job.commandParts[i]); ok=C->execute(String(job.player),parts); break; }
        }
        if(!ok) Serial.printf("[CONTROL] command %u failed\n",job.type);
    }
}

static bool enqueueControl(const ControlJob&job){
    if(!controlQueue) return false;
    return xQueueSend(controlQueue,&job,0)==pdTRUE;
}

static void applyCoverResult(const CoverResult&r){
    if(r.type==COVER_JOB_NOW){
        if(r.generation!=pageGeneration || !nowTitle || String(r.key)!=requestedCurrentCover){if(r.buf)free(r.buf);return;}
        if(!r.ok || !r.buf){failedCurrentCover=String(r.key);if(r.buf)free(r.buf);return;}
        freeCurrentCover();
        currentCoverBuf=r.buf;
        currentCoverDsc.header.cf=LV_COLOR_FORMAT_RGB565;currentCoverDsc.header.w=r.width;currentCoverDsc.header.h=r.height;
        currentCoverDsc.data=(const uint8_t*)currentCoverBuf;currentCoverDsc.data_size=(size_t)r.width*r.height*2;
        nowImage=lv_image_create(content);
        if(!nowImage){freeCurrentCover();return;}
        lv_image_set_src(nowImage,&currentCoverDsc);lv_obj_set_size(nowImage,180,180);lv_image_set_inner_align(nowImage,LV_IMAGE_ALIGN_CONTAIN);lv_obj_align(nowImage,LV_ALIGN_TOP_MID,0,0);
        displayedCover=String(r.key);
        failedCurrentCover="";
        return;
    }
    if(r.type==COVER_JOB_ALBUM){
        if(r.generation!=pageGeneration || !content){if(r.buf)free(r.buf);return;}
        if(displayedAlbumCover.isEmpty() || String(r.key)!=displayedAlbumCover){if(r.buf)free(r.buf);return;}
        if(!r.ok || !r.buf){if(albumCoverPlaceholder)lv_label_set_text(albumCoverPlaceholder,"Kein Cover");return;}
        if(albumImage){lv_obj_del(albumImage);albumImage=nullptr;}
        if(albumCoverBuf){free(albumCoverBuf);albumCoverBuf=nullptr;}
        if(albumCoverPlaceholder){lv_obj_del(albumCoverPlaceholder);albumCoverPlaceholder=nullptr;}
        albumCoverBuf=r.buf;
        albumCoverDsc.header.cf=LV_COLOR_FORMAT_RGB565;albumCoverDsc.header.w=r.width;albumCoverDsc.header.h=r.height;
        albumCoverDsc.data=(const uint8_t*)albumCoverBuf;albumCoverDsc.data_size=(size_t)r.width*r.height*2;
        albumImage=lv_image_create(content);
        if(!albumImage){freeAlbumCover();return;}
        lv_image_set_src(albumImage,&albumCoverDsc);lv_obj_set_size(albumImage,150,150);lv_image_set_inner_align(albumImage,LV_IMAGE_ALIGN_CONTAIN);lv_obj_align(albumImage,LV_ALIGN_TOP_MID,-120,5);
        return;
    }
    if(r.type==COVER_JOB_GRID){
        if(r.generation!=pageGeneration || !r.target){if(r.buf)free(r.buf);return;}
        lv_obj_t*tile=(lv_obj_t*)r.target;
        if(!tile){if(r.buf)free(r.buf);return;}
        if(!r.ok || !r.buf){
            lv_obj_t*placeholder=lv_obj_get_child(tile,0);
            if(placeholder) lv_label_set_text(placeholder,"Kein Cover");
            return;
        }
        lv_obj_t*grid=lv_obj_get_parent(tile);
        // The placeholder is the first child; keep the album title label below it.
        lv_obj_t*placeholder=lv_obj_get_child(tile,0);
        if(placeholder)lv_obj_del(placeholder);
        lv_image_dsc_t*d=new lv_image_dsc_t{};
        if(!d){free(r.buf);return;}
        d->header.cf=LV_COLOR_FORMAT_RGB565;d->header.w=r.width;d->header.h=r.height;d->data=(const uint8_t*)r.buf;d->data_size=(size_t)r.width*r.height*2;
        lv_obj_t*im=lv_image_create(tile);
        if(!im){delete d;free(r.buf);return;}
        lv_image_set_src(im,d);lv_obj_set_size(im,r.size,r.size);lv_image_set_inner_align(im,LV_IMAGE_ALIGN_CONTAIN);lv_obj_align(im,LV_ALIGN_TOP_MID,0,0);
        gridBufs.push_back(r.buf);gridDscs.push_back(d);
    }
}

static void processCoverResults(){
    if(!coverResultQueue)return;
    CoverResult r;
    while(xQueueReceive(coverResultQueue,&r,0)==pdTRUE){
        coverInFlight=false;
        applyCoverResult(r);
        scheduleNextCoverJob();
    }
    if(!coverInFlight) scheduleNextCoverJob();
}

static String currentCoverKey(const LyrionStatus&s){
    if(s.title.isEmpty() && s.artist.isEmpty() && s.album.isEmpty()) return "";

    // Fixed-size FNV-1a key: the CoverJob buffer never truncates long metadata.
    uint32_t hash=2166136261u;
    auto add=[&](const String&v){
        for(size_t i=0;i<v.length();++i){
            hash^=(uint8_t)v[i];
            hash*=16777619u;
        }
    };
    add(s.coverId);
    add(s.title);
    add(s.artist);
    add(s.album);
    hash^=(uint32_t)s.playlistIndex;
    hash*=16777619u;

    char key[12];
    snprintf(key,sizeof(key),"%08lX",(unsigned long)hash);
    return String(key);
}

static void requestCurrentCover(const String&key){
    if(key.isEmpty()){
        requestedCurrentCover="";freeCurrentCover();return;
    }
    if(key==requestedCurrentCover)return;
    requestedCurrentCover=key;
    failedCurrentCover="";
    if(key!=displayedCover) {
        if(nowImage){lv_obj_del(nowImage);nowImage=nullptr;}
        if(currentCoverBuf){free(currentCoverBuf);currentCoverBuf=nullptr;}
        displayedCover="";
        scheduleNextCoverJob();
    }
}

static void renderSearchResults(){
    clear();
    head("Suchergebnisse");

    const String labels[] = {"Künstler", "Alben", "Titel"};
    for(int i=0;i<3;i++){
        lv_obj_t*b=B(content,labels[i],145,42);
        lv_obj_align(b,LV_ALIGN_TOP_MID,-155+i*155,2);
        if((int)searchMode==i) lv_obj_set_style_bg_color(b,lv_color_hex(0x2A5C8A),0);
        lv_obj_add_event_cb(b,[](lv_event_t*e){
            searchMode=(SearchMode)(intptr_t)lv_event_get_user_data(e);
            renderSearchResults();
        },LV_EVENT_CLICKED,(void*)(intptr_t)i);
    }

    lv_obj_t*list=listBox(content,358); lv_obj_align(list,LV_ALIGN_TOP_MID,0,54);
    if(searchMode==SEARCH_ARTISTS){
        listText(list,"KÜNSTLER ("+String(searchArtists.size())+")");
        if(searchArtists.empty()) listText(list,"Keine Künstler gefunden.");
        for(auto&a:searchArtists){
            lv_obj_t*b=listButton(list,a.name);
            lv_obj_set_style_text_color(lv_obj_get_child(b,0),lv_color_white(),0);
        }
    }else if(searchMode==SEARCH_ALBUMS){
        listText(list,"ALBEN ("+String(searchAlbums.size())+")");
        if(searchAlbums.empty()) listText(list,"Keine Alben gefunden.");
        for(auto&a:searchAlbums){
            lv_obj_t*b=listButton(list,a.album);
            lv_obj_add_event_cb(b,[](lv_event_t*e){int id=(int)(intptr_t)lv_event_get_user_data(e);for(auto&x:searchAlbums)if(x.id==id){albumActions(id,x.album);break;}},LV_EVENT_CLICKED,(void*)(intptr_t)a.id);
        }
    }else{
        listText(list,"TITEL ("+String(searchTracks.size())+")");
        if(searchTracks.empty()) listText(list,"Keine Titel gefunden.");
        tracks=searchTracks;
        for(int i=0;i<(int)searchTracks.size();i++){
            lv_obj_t*b=listButton(list,searchTracks[i].title);
            lv_obj_add_event_cb(b,[](lv_event_t*e){trackActions((int)(intptr_t)lv_event_get_user_data(e));},LV_EVENT_CLICKED,(void*)(intptr_t)i);
        }
    }
}
static void renderState(const NavState&st){
    switch(st.kind){
        case SCREEN_HOME: home(nullptr); break; case SCREEN_PLAYERS: players(nullptr); break; case SCREEN_ALBUM_ARTISTS: albumsPage(nullptr); break;
        case SCREEN_ALBUM_GRID: albumGridPage(st.id,st.name); break; case SCREEN_ALBUM: showAlbum(st.id); break; case SCREEN_SEARCH: searchPage(nullptr); break;
        case SCREEN_SEARCH_RESULTS: renderSearchResults(); break; case SCREEN_NOW: nowPage(nullptr); break; case SCREEN_APPS: appsPage(nullptr); break; case SCREEN_RADIOS: radiosPage(nullptr); break; case SCREEN_FAVORITES: favoritesPage(nullptr); break;
        case SCREEN_BROWSE: browsePage(st.name,st.command); break;
    }
}
static void pushState(const NavState&next){ navStack.push_back(currentScreen); currentScreen=next; renderState(currentScreen); }
static void resetHome(){ navStack.clear(); currentScreen=NavState{}; renderState(currentScreen); }
static void showAlbumState(int id){ NavState n; n.kind=SCREEN_ALBUM; n.id=id; pushState(n); }
static bool gridItemNearViewport(const GridPending&g){
    if(!g.container||!g.tile)return false; lv_area_t ca,ta; lv_obj_get_coords(g.container,&ca); lv_obj_get_coords(g.tile,&ta);
    const int margin=0; ca.y1-=margin; ca.y2+=margin; ca.x1-=margin; ca.x2+=margin;
    return !(ta.x2<ca.x1 || ta.x1>ca.x2 || ta.y2<ca.y1 || ta.y1>ca.y2);
}
static void pick(lv_event_t*e){
    int i=(int)(intptr_t)lv_event_get_user_data(e);std::vector<LyrionPlayer>p;
    if(C->getPlayers(p)&&i<(int)p.size()){
        pid=p[i].id;pname=p[i].name;haveLatestStatus=false;latestStatus=LyrionStatus{};
        prefs.putString("player",pid);prefs.putString("name",pname);C->startSubscription(pid);resetHome();
    }
}
static void players(lv_event_t*){
    clear();head("Player auswählen");std::vector<LyrionPlayer>p;
    if(!C->getPlayers(p)){lv_obj_t*l=lv_label_create(content);lv_label_set_text(l,"Lyrion nicht erreichbar");return;}
    lv_obj_t*list=listBox(content,405);
    for(int i=0;i<(int)p.size();i++){
        lv_obj_t*b=listButton(list,(p[i].connected?"Verbunden: ":"Nicht verbunden: ")+p[i].name,58);
        lv_obj_add_event_cb(b,pick,LV_EVENT_CLICKED,(void*)(intptr_t)i);
    }
}
static void nav(lv_event_t*e){
    String s=(const char*)lv_event_get_user_data(e); NavState n;
    if(s=="albums") n.kind=SCREEN_ALBUM_ARTISTS; else if(s=="search") n.kind=SCREEN_SEARCH; else if(s=="now") n.kind=SCREEN_NOW;
    else if(s=="players") n.kind=SCREEN_PLAYERS; else if(s=="apps") n.kind=SCREEN_APPS; else if(s=="favorites") n.kind=SCREEN_FAVORITES; else n.kind=SCREEN_RADIOS; pushState(n);
}
static void home(lv_event_t*){
    clear();head("Lyrion Touch");lv_obj_t*l=lv_label_create(content);lv_label_set_text(l,("Player: "+(pname.isEmpty()?"-":pname)).c_str());lv_obj_align(l,LV_ALIGN_TOP_LEFT,10,5);
    const char*n[]={"Alben-Interpreten","Suche","Aktuelle Wiedergabe","Player wechseln","Anwendungen","Favoriten","Radios"}; const char*i[]={"albums","search","now","players","apps","favorites","radios"};
    for(int idx=0;idx<7;idx++){int row=idx/2,col=idx%2;lv_obj_t*b=B(content,n[idx],210,52);lv_obj_align(b,LV_ALIGN_TOP_MID,col?110:-110,45+row*60);lv_obj_add_event_cb(b,nav,LV_EVENT_CLICKED,(void*)i[idx]);}
}
static void queueBrowseAction(const LyrionBrowseAction&a){
    if(pid.isEmpty()||!a.valid||a.parts.empty())return; ControlJob job;job.type=CONTROL_BROWSE_EXEC;job.commandCount=(uint8_t)min((size_t)8,a.parts.size());
    for(uint8_t i=0;i<job.commandCount;i++) strncpy(job.commandParts[i],a.parts[i].c_str(),sizeof(job.commandParts[i])-1);
    strncpy(job.player,pid.c_str(),sizeof(job.player)-1); if(!enqueueControl(job)) Serial.println("[CONTROL] browse queue full");
}
static void submitBrowseInput(lv_event_t*e){
    lv_obj_t*ta=(lv_obj_t*)lv_event_get_user_data(e);
    if(!ta||!pendingBrowseInputAction.valid)return;
    String q=lv_textarea_get_text(ta);q.trim();if(q.isEmpty())return;
    LyrionBrowseAction a=pendingBrowseInputAction;
    for(String&part:a.parts){int pos=part.indexOf("__TAGGEDINPUT__");while(pos>=0){part.replace("__TAGGEDINPUT__",q);pos=part.indexOf("__TAGGEDINPUT__");}}
    if(pendingBrowseInputIsGo){NavState n;n.kind=SCREEN_BROWSE;n.name=pendingBrowseInputTitle;n.command=a.parts;pushState(n);}else queueBrowseAction(a);
}
static void openBrowseInput(const String&title,const LyrionBrowseAction&a,bool isGo){
    pendingBrowseInputAction=a;pendingBrowseInputIsGo=isGo;pendingBrowseInputTitle=title;
    clear();head(title.c_str());
    lv_obj_t*ta=lv_textarea_create(content);lv_obj_set_size(ta,430,58);lv_obj_align(ta,LV_ALIGN_TOP_MID,0,8);lv_textarea_set_one_line(ta,true);lv_textarea_set_placeholder_text(ta,"Suche …");
    lv_obj_t*b=B(content,"Suchen",150,50);lv_obj_align(b,LV_ALIGN_TOP_MID,0,72);lv_obj_add_event_cb(b,submitBrowseInput,LV_EVENT_CLICKED,ta);
    lv_obj_t*k=lv_keyboard_create(content);lv_obj_set_size(k,470,245);lv_obj_align(k,LV_ALIGN_BOTTOM_MID,0,0);lv_keyboard_set_textarea(k,ta);
}
static void browseItemActions(const LyrionBrowseItem&item){
    lv_obj_t*modal=lv_obj_create(lv_screen_active());lv_obj_set_size(modal,430,235);lv_obj_center(modal);
    lv_obj_set_style_radius(modal,14,0);lv_obj_set_style_pad_all(modal,12,0);lv_obj_set_style_bg_color(modal,lv_color_hex(0x1B1F26),0);lv_obj_set_style_border_width(modal,1,0);
    lv_obj_t*title=lv_label_create(modal);lv_label_set_text(title,item.text.c_str());lv_label_set_long_mode(title,LV_LABEL_LONG_DOT);lv_obj_set_width(title,390);lv_obj_align(title,LV_ALIGN_TOP_MID,0,4);
    int y=48;
    if(item.go.valid){
        lv_obj_t*b=B(modal,"Öffnen",390,56);lv_obj_align(b,LV_ALIGN_TOP_MID,0,y);y+=62;
        lv_obj_add_event_cb(b,[](lv_event_t*e){
            const LyrionBrowseItem*item=(const LyrionBrowseItem*)lv_event_get_user_data(e);
            NavState n;n.kind=SCREEN_BROWSE;n.name=item->text;n.command=item->go.parts;closeModal(e);pushState(n);
        },LV_EVENT_CLICKED,(void*)&item);
    }
    if(item.play.valid){
        lv_obj_t*b=B(modal,"Jetzt abspielen",390,56);lv_obj_align(b,LV_ALIGN_TOP_MID,0,y);y+=62;
        lv_obj_add_event_cb(b,[](lv_event_t*e){
            const LyrionBrowseItem*item=(const LyrionBrowseItem*)lv_event_get_user_data(e);queueBrowseAction(item->play);closeModal(e);
        },LV_EVENT_CLICKED,(void*)&item);
    }
    lv_obj_t*bc=B(modal,"Abbrechen",190,42);lv_obj_align(bc,LV_ALIGN_BOTTOM_MID,0,-4);lv_obj_add_event_cb(bc,closeModal,LV_EVENT_CLICKED,nullptr);
}

static void browsePick(lv_event_t*e){
    int i=(int)(intptr_t)lv_event_get_user_data(e);if(i<0||i>=(int)browseItems.size())return;
    const auto&item=browseItems[i];
    if(item.back){back(nullptr);return;}
    if(item.inputChars && item.go.valid){openBrowseInput(item.text,item.go,true);return;}
    String type=item.type;type.toLowerCase();
    if(item.go.valid && item.play.valid && type.indexOf("album")>=0){browseItemActions(item);return;}
    if(item.go.valid){NavState n;n.kind=SCREEN_BROWSE;n.name=item.text;n.command=item.go.parts;pushState(n);return;}
    if(item.play.valid){queueBrowseAction(item.play);return;}
}
static void browsePage(const String&title,const std::vector<String>&parts){LyrionBrowsePage page;if(!C->browse(pid,parts,page)){clear();head(title.c_str());lv_obj_t*l=lv_label_create(content);lv_label_set_text(l,"Lyrion-Menü konnte nicht geladen werden.");lv_obj_align(l,LV_ALIGN_TOP_MID,0,20);return;}browseItems=page.items;clear();head(title.isEmpty()?page.title.c_str():title.c_str());lv_obj_t*list=listBox(content,405);if(browseItems.empty()){listText(list,"Keine Einträge vorhanden.");return;}for(int i=0;i<(int)browseItems.size();i++){lv_obj_t*b=listButton(list,browseItems[i].text,54);lv_obj_add_event_cb(b,browsePick,LV_EVENT_CLICKED,(void*)(intptr_t)i);}}
static void appsPage(lv_event_t*){if(!C->getMyApps(pid,browseItems)){clear();head("Anwendungen");lv_obj_t*l=lv_label_create(content);lv_label_set_text(l,"Anwendungen konnten nicht geladen werden.");lv_obj_align(l,LV_ALIGN_TOP_MID,0,20);return;}clear();head("Anwendungen");lv_obj_t*list=listBox(content,405);for(int i=0;i<(int)browseItems.size();i++){lv_obj_t*b=listButton(list,browseItems[i].text,54);lv_obj_add_event_cb(b,browsePick,LV_EVENT_CLICKED,(void*)(intptr_t)i);}}
static std::vector<LyrionBrowseItem> radioFavoritesKeep;
static void favoritePick(lv_event_t*e){
    int i=(int)(intptr_t)lv_event_get_user_data(e);
    if(i<0||i>=(int)radioFavoritesKeep.size())return;
    queueBrowseAction(radioFavoritesKeep[i].play);
}
static void radioPick(lv_event_t*e){
    int i=(int)(intptr_t)lv_event_get_user_data(e);
    if(i<0||i>=(int)browseItems.size())return;
    const auto&item=browseItems[i];
    if(item.go.valid){NavState n;n.kind=SCREEN_BROWSE;n.name=item.text;n.command=item.go.parts;pushState(n);return;}
    if(item.play.valid)queueBrowseAction(item.play);
}
static void radioSearchPick(lv_event_t*e){
    int i=(int)(intptr_t)lv_event_get_user_data(e);
    if(i<0||i>=(int)radioSearchItems.size())return;
    const auto&item=radioSearchItems[i];
    if(item.go.valid){NavState n;n.kind=SCREEN_BROWSE;n.name=item.text;n.command=item.go.parts;pushState(n);return;}
    if(item.play.valid)queueBrowseAction(item.play);
}
static void renderRadioSearchResults(){
    clear();head(("Radiosuche: "+radioSearchQuery).c_str());
    lv_obj_t*top=B(content,"Alle Radios",150,42);lv_obj_align(top,LV_ALIGN_TOP_LEFT,8,2);
    lv_obj_add_event_cb(top,[](lv_event_t*){radioSearchQuery="";radiosPage(nullptr);},LV_EVENT_CLICKED,nullptr);
    lv_obj_t*list=listBox(content,350);lv_obj_align(list,LV_ALIGN_TOP_MID,0,52);
    if(radioSearchItems.empty()){listText(list,"Keine Radiosender gefunden.");return;}
    for(int i=0;i<(int)radioSearchItems.size();i++){
        lv_obj_t*b=listButton(list,radioSearchItems[i].text,54);
        lv_obj_add_event_cb(b,radioSearchPick,LV_EVENT_CLICKED,(void*)(intptr_t)i);
    }
}
static void radioSearchSubmit(lv_event_t*e){
    lv_obj_t*ta=(lv_obj_t*)lv_event_get_user_data(e);String q=lv_textarea_get_text(ta);q.trim();if(q.isEmpty())return;
    if(C->searchRadios(q,radioSearchItems)){radioSearchQuery=q;renderRadioSearchResults();}
}
static void openRadioSearch(){
    clear();head("Radiosender suchen");
    lv_obj_t*ta=lv_textarea_create(content);lv_obj_set_size(ta,430,58);lv_obj_align(ta,LV_ALIGN_TOP_MID,0,8);lv_textarea_set_one_line(ta,true);lv_textarea_set_placeholder_text(ta,"Radiosender …");
    lv_obj_t*b=B(content,"Suchen",150,50);lv_obj_align(b,LV_ALIGN_TOP_MID,0,72);lv_obj_add_event_cb(b,radioSearchSubmit,LV_EVENT_CLICKED,ta);
    lv_obj_t*k=lv_keyboard_create(content);lv_obj_set_size(k,470,245);lv_obj_align(k,LV_ALIGN_BOTTOM_MID,0,0);lv_keyboard_set_textarea(k,ta);
}
static void radiosPage(lv_event_t*){
    radioSearchQuery="";
    radioFavoritesKeep.clear();
    const bool favOk=C->getFavorites(radioFavoritesKeep);
    const bool radioOk=C->getRadios(browseItems);
    clear();head("Radios");
    lv_obj_t*search=B(content,"Radiosender suchen",205,42);lv_obj_align(search,LV_ALIGN_TOP_MID,0,2);lv_obj_add_event_cb(search,[](lv_event_t*){openRadioSearch();},LV_EVENT_CLICKED,nullptr);
    lv_obj_t*list=listBox(content,350);lv_obj_align(list,LV_ALIGN_TOP_MID,0,52);
    if(favOk && !radioFavoritesKeep.empty()){
        listText(list,"FAVORITEN");
        for(int i=0;i<(int)radioFavoritesKeep.size();i++){
            lv_obj_t*b=listButton(list,radioFavoritesKeep[i].text,54);lv_obj_add_event_cb(b,favoritePick,LV_EVENT_CLICKED,(void*)(intptr_t)i);
        }
    }
    if(radioOk && !browseItems.empty()){
        listText(list,"RADIOSENDER");
        for(int i=0;i<(int)browseItems.size();i++){
            lv_obj_t*b=listButton(list,browseItems[i].text,54);lv_obj_add_event_cb(b,radioPick,LV_EVENT_CLICKED,(void*)(intptr_t)i);
        }
    }
    if((!favOk||radioFavoritesKeep.empty())&&(!radioOk||browseItems.empty())) listText(list,"Keine Radios oder Favoriten vorhanden.");
}

static void favoritesPage(lv_event_t*){
    radioFavoritesKeep.clear();
    const bool ok=C->getFavorites(radioFavoritesKeep);
    browseItems=radioFavoritesKeep;
    clear();head("Favoriten");
    lv_obj_t*list=listBox(content,405);
    if(!ok||browseItems.empty()){listText(list,"Keine Favoriten vorhanden.");return;}
    for(int i=0;i<(int)browseItems.size();i++){
        lv_obj_t*b=listButton(list,browseItems[i].text,54);
        lv_obj_add_event_cb(b,browsePick,LV_EVENT_CLICKED,(void*)(intptr_t)i);
    }
}


static void closeModal(lv_event_t*e){
    lv_obj_t*m=lv_obj_get_parent((lv_obj_t*)lv_event_get_current_target(e));
    if(m)lv_obj_del(m);
}

static void queueAlbumControl(uint8_t type,int albumId){
    if(albumId<=0){Serial.printf("[CONTROL] invalid album id=%d\n",albumId);return;}
    if(pid.isEmpty()){Serial.println("[CONTROL] no player selected");return;}
    ControlJob job;
    job.type=type;
    job.albumId=albumId;
    strncpy(job.player,pid.c_str(),sizeof(job.player)-1);
    Serial.printf("[CONTROL] queue type=%u album=%d player=%s\n",type,albumId,job.player);
    if(!enqueueControl(job)) Serial.println("[CONTROL] album queue full");
}

static void queueTrackControl(uint8_t type,int trackIndex){
    if(trackIndex<0||trackIndex>=(int)tracks.size())return;
    ControlJob job;
    job.type=type;
    job.albumId=tracks[trackIndex].id;
    strncpy(job.player,pid.c_str(),sizeof(job.player)-1);
    if(!enqueueControl(job)) Serial.println("[CONTROL] track queue full");
}

static void albumActions(int albumId,const String&name){
    lv_obj_t*modal=lv_obj_create(lv_screen_active());
    lv_obj_set_size(modal,430,330);lv_obj_center(modal);
    lv_obj_set_style_radius(modal,14,0);lv_obj_set_style_pad_all(modal,12,0);
    lv_obj_set_style_bg_color(modal,lv_color_hex(0x1B1F26),0);lv_obj_set_style_border_width(modal,1,0);
    lv_obj_t*title=lv_label_create(modal);lv_label_set_text(title,name.c_str());
    lv_label_set_long_mode(title,LV_LABEL_LONG_DOT);lv_obj_set_width(title,390);lv_obj_align(title,LV_ALIGN_TOP_MID,0,4);
    lv_obj_t*b1=B(modal,"Jetzt abspielen",390,56),*b2=B(modal,"Zur Wiedergabeliste",390,56),*b3=B(modal,"Als Nächstes spielen",390,56);
    lv_obj_t*b4=B(modal,"Öffnen",188,42),*bc=B(modal,"Abbrechen",188,42);
    lv_obj_align(b1,LV_ALIGN_TOP_MID,0,48);lv_obj_align(b2,LV_ALIGN_TOP_MID,0,108);lv_obj_align(b3,LV_ALIGN_TOP_MID,0,168);
    lv_obj_align(b4,LV_ALIGN_BOTTOM_LEFT,8,-4);lv_obj_align(bc,LV_ALIGN_BOTTOM_RIGHT,-8,-4);
    lv_obj_add_event_cb(b1,[](lv_event_t*e){int id=(int)(intptr_t)lv_event_get_user_data(e);queueAlbumControl(CONTROL_ALBUM_LOAD,id);closeModal(e);},LV_EVENT_CLICKED,(void*)(intptr_t)albumId);
    lv_obj_add_event_cb(b2,[](lv_event_t*e){int id=(int)(intptr_t)lv_event_get_user_data(e);queueAlbumControl(CONTROL_ALBUM_ADD,id);closeModal(e);},LV_EVENT_CLICKED,(void*)(intptr_t)albumId);
    lv_obj_add_event_cb(b3,[](lv_event_t*e){int id=(int)(intptr_t)lv_event_get_user_data(e);queueAlbumControl(CONTROL_ALBUM_INSERT,id);closeModal(e);},LV_EVENT_CLICKED,(void*)(intptr_t)albumId);
    lv_obj_add_event_cb(b4,[](lv_event_t*e){int id=(int)(intptr_t)lv_event_get_user_data(e);closeModal(e);showAlbumState(id);},LV_EVENT_CLICKED,(void*)(intptr_t)albumId);
    lv_obj_add_event_cb(bc,closeModal,LV_EVENT_CLICKED,nullptr);
}

static void trackActions(int index){
    if(index<0||index>=(int)tracks.size())return;
    lv_obj_t*modal=lv_obj_create(lv_screen_active());lv_obj_set_size(modal,430,300);lv_obj_center(modal);
    lv_obj_set_style_radius(modal,14,0);lv_obj_set_style_pad_all(modal,12,0);lv_obj_set_style_bg_color(modal,lv_color_hex(0x1B1F26),0);lv_obj_set_style_border_width(modal,1,0);
    lv_obj_t*title=lv_label_create(modal);lv_label_set_text(title,tracks[index].title.c_str());lv_label_set_long_mode(title,LV_LABEL_LONG_DOT);lv_obj_set_width(title,390);lv_obj_align(title,LV_ALIGN_TOP_MID,0,4);
    lv_obj_t*b1=B(modal,"Jetzt abspielen",390,58),*b2=B(modal,"Zur Wiedergabeliste",390,58),*b3=B(modal,"Als Nächstes spielen",390,58),*bc=B(modal,"Abbrechen",190,42);
    lv_obj_align(b1,LV_ALIGN_TOP_MID,0,48);lv_obj_align(b2,LV_ALIGN_TOP_MID,0,110);lv_obj_align(b3,LV_ALIGN_TOP_MID,0,172);lv_obj_align(bc,LV_ALIGN_BOTTOM_MID,0,0);
    lv_obj_add_event_cb(b1,[](lv_event_t*e){queueTrackControl(CONTROL_TRACK_LOAD,(int)(intptr_t)lv_event_get_user_data(e));closeModal(e);},LV_EVENT_CLICKED,(void*)(intptr_t)index);
    lv_obj_add_event_cb(b2,[](lv_event_t*e){queueTrackControl(CONTROL_TRACK_ADD,(int)(intptr_t)lv_event_get_user_data(e));closeModal(e);},LV_EVENT_CLICKED,(void*)(intptr_t)index);
    lv_obj_add_event_cb(b3,[](lv_event_t*e){queueTrackControl(CONTROL_TRACK_INSERT,(int)(intptr_t)lv_event_get_user_data(e));closeModal(e);},LV_EVENT_CLICKED,(void*)(intptr_t)index);
    lv_obj_add_event_cb(bc,closeModal,LV_EVENT_CLICKED,nullptr);
}

static void showAlbum(int id){
    clear();head("Album");tracks.clear();
    if(!C->getAlbumTracks(id,tracks) || tracks.empty())return;

    const String albumName=tracks[0].album;
    const String artistName=tracks[0].artist;

    lv_obj_t*meta=lv_obj_create(content);
    lv_obj_set_size(meta,265,190);lv_obj_align(meta,LV_ALIGN_TOP_RIGHT,-8,4);
    lv_obj_set_style_pad_all(meta,6,0);lv_obj_set_style_border_width(meta,0,0);lv_obj_set_style_bg_opa(meta,LV_OPA_TRANSP,0);

    lv_obj_t*albumLabel=lv_label_create(meta);
    lv_label_set_text(albumLabel,albumName.c_str());
    lv_label_set_long_mode(albumLabel,LV_LABEL_LONG_WRAP);
    lv_obj_set_width(albumLabel,245);lv_obj_set_height(albumLabel,62);
    lv_obj_align(albumLabel,LV_ALIGN_TOP_LEFT,0,0);

    lv_obj_t*artistLabel=lv_label_create(meta);
    lv_label_set_text(artistLabel,artistName.c_str());
    lv_label_set_long_mode(artistLabel,LV_LABEL_LONG_DOT);
    lv_obj_set_width(artistLabel,245);lv_obj_align(artistLabel,LV_ALIGN_TOP_LEFT,0,68);

    lv_obj_t*actions=B(meta,"Album abspielen",220,44);
    lv_obj_align(actions,LV_ALIGN_TOP_LEFT,0,108);
    // Keep the album id on the button itself. This avoids depending on the
    // mutable global track vector when the click event is processed.
    lv_obj_add_event_cb(actions,[](lv_event_t*e){
        int id=(int)(intptr_t)lv_event_get_user_data(e);
        Serial.printf("[CONTROL] Album abspielen id=%d player=%s\n",id,pid.c_str());
        if(id>0) queueAlbumControl(CONTROL_ALBUM_LOAD,id);
    },LV_EVENT_CLICKED,(void*)(intptr_t)tracks[0].albumId);

    const String coverId=tracks[0].coverId;
    albumCoverPlaceholder=lv_label_create(content);
    lv_label_set_text(albumCoverPlaceholder,coverId.isEmpty()?"Kein Cover":"Cover wird geladen …");
    lv_obj_set_width(albumCoverPlaceholder,150);lv_obj_set_height(albumCoverPlaceholder,150);
    lv_obj_set_style_text_align(albumCoverPlaceholder,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(albumCoverPlaceholder,LV_ALIGN_TOP_LEFT,8,8);

    displayedAlbumCover=coverId;
    if(!coverId.isEmpty()){
        pendingAlbumJob=CoverJob{};pendingAlbumJob.type=COVER_JOB_ALBUM;pendingAlbumJob.generation=pageGeneration;pendingAlbumJob.size=145;
        jobString(pendingAlbumJob.key,sizeof(pendingAlbumJob.key),coverId);
        jobString(pendingAlbumJob.url,sizeof(pendingAlbumJob.url),C->coverUrl(coverId));
        albumJobPending=true;
    }

    lv_obj_t*list=listBox(content,210);
    for(int i=0;i<(int)tracks.size();i++){
        lv_obj_t*b=listButton(list,String(tracks[i].trackNum)+". "+tracks[i].title,44);
        lv_obj_add_event_cb(b,[](lv_event_t*ev){trackActions((int)(intptr_t)lv_event_get_user_data(ev));},LV_EVENT_CLICKED,(void*)(intptr_t)i);
    }
    lv_obj_add_event_cb(content,[](lv_event_t*){ if(!coverInFlight) scheduleNextCoverJob(); },LV_EVENT_SCROLL,nullptr);
    scheduleNextCoverJob();
}

static void albumPick(lv_event_t*e){showAlbumState((int)(intptr_t)lv_event_get_user_data(e));}

static String albumArtworkKey(const LyrionAlbum&a){
    if(!a.artworkTrackId.isEmpty()) return a.artworkTrackId;
    return a.coverId;
}

static void artistPick(lv_event_t*e){
    int i=(int)(intptr_t)lv_event_get_user_data(e);
    if(i<0||i>=(int)albumArtists.size())return;
    NavState n;n.kind=SCREEN_ALBUM_GRID;n.id=albumArtists[i].id;n.name=albumArtists[i].name;pushState(n);
}

static void addArtistTiles(lv_obj_t*g,int first){
    for(int i=first;i<(int)albumArtists.size();i++){
        lv_obj_t*tile=lv_obj_create(g);
        lv_obj_set_size(tile,145,170);
        lv_obj_set_scrollable(tile,false);
        lv_obj_add_flag(tile,LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_pad_all(tile,4,0);
        lv_obj_set_style_bg_color(tile,lv_color_hex(0x1B1F26),0);
        lv_obj_set_style_border_width(tile,0,0);
        lv_obj_set_style_radius(tile,0,0);
        const String key=albumArtists[i].portraitId;
        lv_obj_t*ph=lv_label_create(tile);
        lv_label_set_text(ph,key.isEmpty()?"":"Bild wird geladen …");
        lv_obj_set_width(ph,137);lv_obj_set_height(ph,122);
        lv_obj_set_style_text_align(ph,LV_TEXT_ALIGN_CENTER,0);
        lv_obj_set_style_text_color(ph,lv_color_white(),0);
        lv_obj_align(ph,LV_ALIGN_TOP_MID,0,48);
        lv_obj_add_flag(ph,LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_t*l=lv_label_create(tile);
        lv_label_set_text(l,albumArtists[i].name.c_str());
        lv_label_set_long_mode(l,LV_LABEL_LONG_DOT);
        lv_obj_set_width(l,137);
        lv_obj_set_style_text_color(l,lv_color_white(),0);
        lv_obj_align(l,LV_ALIGN_BOTTOM_MID,0,0);
        lv_obj_add_flag(l,LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_clickable(tile,true);
        lv_obj_add_event_cb(tile,artistPick,LV_EVENT_SHORT_CLICKED,(void*)(intptr_t)i);
        if(!key.isEmpty())gridPending.push_back({pageGeneration,g,tile,key,C->artistPortraitUrl(key)});
    }
}

static void loadMoreArtists(lv_obj_t*g){
    if(!artistMore||artistLoadBusy)return;
    const int32_t savedScrollY=lv_obj_get_scroll_y(g);
    artistLoadBusy=true;
    std::vector<LyrionArtist>batch;
    if(!C->getArtists(artistLoadStart,60,batch,true)){artistLoadBusy=false;return;}
    int old=(int)albumArtists.size();
    albumArtists.insert(albumArtists.end(),batch.begin(),batch.end());
    artistLoadStart+=(int)batch.size();
    artistMore=((int)batch.size()>=60);
    if(!batch.empty()){
        addArtistTiles(g,old);
        lv_obj_update_layout(g);
        lv_obj_scroll_to_y(g,savedScrollY,LV_ANIM_OFF);
    }
    artistLoadBusy=false;
    if(!coverInFlight)scheduleNextCoverJob();
}

static void artistGridScrollEnd(lv_event_t*e){
    lv_obj_t*g=(lv_obj_t*)lv_event_get_current_target(e);
    if(lv_obj_get_scroll_bottom(g)<180)loadMoreArtists(g);
    if(!coverInFlight)scheduleNextCoverJob();
}

static void albumsPage(lv_event_t*){
    clear();head("Alben-Interpreten");albumArtists.clear();artistLoadStart=0;artistMore=true;artistLoadBusy=false;
    if(!C->getArtists(0,60,albumArtists,true)){
        lv_obj_t*l=lv_label_create(content);lv_label_set_text(l,"Interpreten konnten nicht geladen werden.");lv_obj_align(l,LV_ALIGN_TOP_MID,0,20);return;
    }
    artistLoadStart=(int)albumArtists.size();artistMore=((int)albumArtists.size()>=60);
    lv_obj_t*g=lv_obj_create(content);
    lv_obj_set_size(g,470,405);lv_obj_align(g,LV_ALIGN_TOP_MID,0,0);
    lv_obj_set_scrollable(g,true);lv_obj_set_scrollbar_mode(g,LV_SCROLLBAR_MODE_OFF);lv_obj_set_scroll_elastic(g,false);lv_obj_set_scroll_dir(g,LV_DIR_VER);
    lv_obj_set_style_bg_color(g,lv_color_hex(0x101216),0);lv_obj_set_style_bg_opa(g,LV_OPA_COVER,0);lv_obj_set_style_border_width(g,0,0);lv_obj_set_style_radius(g,0,0);
    lv_obj_set_flex_flow(g,LV_FLEX_FLOW_ROW_WRAP);lv_obj_set_style_pad_all(g,6,0);lv_obj_set_style_pad_row(g,8,0);lv_obj_set_style_pad_column(g,8,0);
    addArtistTiles(g,0);
    lv_obj_update_layout(g);
    lv_obj_add_event_cb(g,artistGridScrollEnd,LV_EVENT_SCROLL_END,nullptr);
    scheduleNextCoverJob();
}

static void addAlbumTiles(lv_obj_t*g,int first){
    for(int i=first;i<(int)albums.size();i++){
        lv_obj_t*tile=lv_obj_create(g);
        lv_obj_set_size(tile,145,170);lv_obj_set_scrollable(tile,false);lv_obj_add_flag(tile,LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_pad_all(tile,4,0);lv_obj_set_style_bg_color(tile,lv_color_hex(0x1B1F26),0);lv_obj_set_style_border_width(tile,0,0);lv_obj_set_style_radius(tile,0,0);
        const String art=albumArtworkKey(albums[i]);
        lv_obj_t*ph=lv_label_create(tile);lv_label_set_text(ph,art.isEmpty()?"Kein Cover":"Cover wird geladen …");lv_obj_align(ph,LV_ALIGN_TOP_MID,0,45);lv_obj_add_flag(ph,LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_t*l=lv_label_create(tile);String label=albums[i].album;if(albums[i].year>0)label+="\n"+String(albums[i].year);lv_label_set_text(l,label.c_str());lv_label_set_long_mode(l,LV_LABEL_LONG_DOT);lv_obj_set_width(l,137);lv_obj_set_style_text_color(l,lv_color_white(),0);lv_obj_align(l,LV_ALIGN_BOTTOM_MID,0,0);lv_obj_add_flag(l,LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_clickable(tile,true);lv_obj_add_event_cb(tile,albumPick,LV_EVENT_SHORT_CLICKED,(void*)(intptr_t)albums[i].id);
        lv_obj_add_event_cb(tile,[](lv_event_t*e){int id=(int)(intptr_t)lv_event_get_user_data(e);for(auto&a:albums)if(a.id==id){albumActions(id,a.album);break;}},LV_EVENT_LONG_PRESSED,(void*)(intptr_t)albums[i].id);
        if(!art.isEmpty())gridPending.push_back({pageGeneration,g,tile,art,C->coverUrl(art)});
    }
}

static void loadMoreAlbums(lv_obj_t*g){
    if(!albumMore||albumLoadBusy||albumGridArtistId<=0)return;
    const int32_t savedScrollY=lv_obj_get_scroll_y(g);
    albumLoadBusy=true;
    std::vector<LyrionAlbum>batch;
    if(!C->getAlbumsByArtist(albumGridArtistId,albumLoadStart,50,batch)){albumLoadBusy=false;return;}
    int old=(int)albums.size();
    albums.insert(albums.end(),batch.begin(),batch.end());
    albumLoadStart+=(int)batch.size();
    albumMore=((int)batch.size()>=50);
    if(!batch.empty()){
        addAlbumTiles(g,old);
        lv_obj_update_layout(g);
        lv_obj_scroll_to_y(g,savedScrollY,LV_ANIM_OFF);
    }
    albumLoadBusy=false;
    if(!coverInFlight)scheduleNextCoverJob();
}

static void albumGridScrollEnd(lv_event_t*e){
    lv_obj_t*g=(lv_obj_t*)lv_event_get_current_target(e);
    if(lv_obj_get_scroll_bottom(g)<180)loadMoreAlbums(g);
    if(!coverInFlight)scheduleNextCoverJob();
}

static void albumGridPage(int artistId,const String&artistName){
    clear();albums.clear();albumGridArtistId=artistId;albumLoadStart=0;albumMore=true;albumLoadBusy=false;head(("Alben: "+artistName).c_str());
    if(!C->getAlbumsByArtist(artistId,0,50,albums)){
        lv_obj_t*l=lv_label_create(content);lv_label_set_text(l,"Alben konnten nicht geladen werden.");lv_obj_align(l,LV_ALIGN_TOP_MID,0,20);return;
    }
    albumLoadStart=(int)albums.size();albumMore=((int)albums.size()>=50);
    if(albums.empty()){
        lv_obj_t*l=lv_label_create(content);lv_label_set_text(l,"Keine Alben gefunden.");lv_obj_align(l,LV_ALIGN_TOP_MID,0,20);return;
    }
    lv_obj_t*g=lv_obj_create(content);
    lv_obj_set_size(g,470,405);lv_obj_align(g,LV_ALIGN_TOP_MID,0,0);
    lv_obj_set_scrollable(g,true);lv_obj_set_scrollbar_mode(g,LV_SCROLLBAR_MODE_OFF);lv_obj_set_scroll_elastic(g,false);lv_obj_set_scroll_dir(g,LV_DIR_VER);
    lv_obj_set_style_bg_color(g,lv_color_hex(0x101216),0);lv_obj_set_style_bg_opa(g,LV_OPA_COVER,0);lv_obj_set_style_border_width(g,0,0);lv_obj_set_style_radius(g,0,0);
    lv_obj_set_flex_flow(g,LV_FLEX_FLOW_ROW_WRAP);lv_obj_set_style_pad_all(g,6,0);lv_obj_set_style_pad_row(g,8,0);lv_obj_set_style_pad_column(g,8,0);
    addAlbumTiles(g,0);
    lv_obj_update_layout(g);
    lv_obj_add_event_cb(g,albumGridScrollEnd,LV_EVENT_SCROLL_END,nullptr);
    scheduleNextCoverJob();
}

static void searchDo(lv_event_t*e){
    lv_obj_t*ta=(lv_obj_t*)lv_event_get_user_data(e);String q=lv_textarea_get_text(ta);if(q.isEmpty())return;
    if(!C->search(q,searchArtists,searchAlbums,searchTracks))return;
    searchMode=SEARCH_ALBUMS;
    NavState n;n.kind=SCREEN_SEARCH_RESULTS;n.name=q;pushState(n);
}
static void searchPage(lv_event_t*){
    clear();head("Suche");lv_obj_t*ta=lv_textarea_create(content);lv_obj_set_size(ta,430,58);lv_obj_align(ta,LV_ALIGN_TOP_MID,0,8);lv_textarea_set_one_line(ta,true);lv_textarea_set_placeholder_text(ta,"Künstler, Album oder Titel");
    lv_obj_t*b=B(content,"Suchen",150,50);lv_obj_align(b,LV_ALIGN_TOP_MID,0,72);lv_obj_add_event_cb(b,searchDo,LV_EVENT_CLICKED,ta);lv_obj_t*k=lv_keyboard_create(content);lv_obj_set_size(k,470,245);lv_obj_align(k,LV_ALIGN_BOTTOM_MID,0,0);lv_keyboard_set_textarea(k,ta);
}

static void showTimeFromSlider(){
    if(!nowProgress || !nowTime || !haveLatestStatus || latestStatus.duration<=0) return;
    int sec=lv_slider_get_value(nowProgress);
    int total=(int)lround(latestStatus.duration);
    char buf[32];
    snprintf(buf,sizeof(buf),"%d:%02d / %d:%02d",sec/60,sec%60,total/60,total%60);
    lv_label_set_text(nowTime,buf);
}

static void nowPage(lv_event_t*){
    clear();
    head("Aktuelle Wiedergabe");
    nowTitle=lv_label_create(content);
    nowArtist=lv_label_create(content);
    nowAlbum=lv_label_create(content);
    lv_label_set_text(nowTitle,"Lade …");
    lv_label_set_text(nowArtist,"");
    lv_label_set_text(nowAlbum,"");
    lv_obj_align(nowTitle,LV_ALIGN_TOP_MID,0,190);
    lv_obj_align(nowArtist,LV_ALIGN_TOP_MID,0,218);
    lv_obj_align(nowAlbum,LV_ALIGN_TOP_MID,0,244);

    nowProgress=lv_slider_create(content);
    lv_obj_set_width(nowProgress,400);
    lv_slider_set_range(nowProgress,0,1);
    lv_obj_align(nowProgress,LV_ALIGN_TOP_MID,0,275);
    lv_obj_add_event_cb(nowProgress,[](lv_event_t*){userSeeking=true;},LV_EVENT_PRESSED,nullptr);
    lv_obj_add_event_cb(nowProgress,[](lv_event_t*){if(userSeeking)showTimeFromSlider();},LV_EVENT_VALUE_CHANGED,nullptr);
    lv_obj_add_event_cb(nowProgress,[](lv_event_t*e){
        lv_obj_t*slider=(lv_obj_t*)lv_event_get_target(e);
        if(haveLatestStatus && latestStatus.duration>0){
            float seconds=(float)lv_slider_get_value(slider);
            latestStatus.elapsed=seconds;
            latestStatusMillis=millis();
            ControlJob job;
            job.type=CONTROL_SEEK;
            job.seconds=seconds;
            strncpy(job.player,pid.c_str(),sizeof(job.player)-1);
            if(!enqueueControl(job)) Serial.println("[CONTROL] seek queue full");
        }
        userSeeking=false;
    },LV_EVENT_RELEASED,nullptr);

    nowTime=lv_label_create(content);
    lv_label_set_text(nowTime,"0:00 / 0:00");
    lv_obj_align(nowTime,LV_ALIGN_TOP_MID,0,292);

    lv_obj_t*volIcon=lv_label_create(content);
    lv_label_set_text(volIcon,LV_SYMBOL_VOLUME_MID);
    lv_obj_align(volIcon,LV_ALIGN_TOP_LEFT,28,314);
    nowVolValue=lv_label_create(content);
    lv_label_set_text(nowVolValue,"0 %");
    lv_obj_set_width(nowVolValue,52);
    lv_obj_set_style_text_align(nowVolValue,LV_TEXT_ALIGN_RIGHT,0);
    lv_obj_align(nowVolValue,LV_ALIGN_TOP_RIGHT,-28,311);
    nowVol=lv_slider_create(content);
    lv_slider_set_range(nowVol,0,100);
    lv_obj_set_width(nowVol,350);
    lv_obj_align(nowVol,LV_ALIGN_TOP_MID,0,330);
    lv_obj_add_event_cb(nowVol,[](lv_event_t*e){
        int v=lv_slider_get_value((lv_obj_t*)lv_event_get_target(e));
        if(nowVolValue) lv_label_set_text(nowVolValue,(String(v)+" %").c_str());
    },LV_EVENT_VALUE_CHANGED,nullptr);
    lv_obj_add_event_cb(nowVol,[](lv_event_t*e){
        int v=lv_slider_get_value((lv_obj_t*)lv_event_get_target(e));
        latestStatus.volume=v;
        ControlJob job;
        job.type=CONTROL_VOLUME;
        job.value=v;
        strncpy(job.player,pid.c_str(),sizeof(job.player)-1);
        if(!enqueueControl(job)) Serial.println("[CONTROL] volume queue full");
    },LV_EVENT_RELEASED,nullptr);

    lv_obj_t*p=B(content,LV_SYMBOL_PREV,80,50);
    lv_obj_align(p,LV_ALIGN_TOP_LEFT,25,355);
    lv_obj_add_event_cb(p,[](lv_event_t*){
        ControlJob job;
        job.type=CONTROL_PREVIOUS;
        strncpy(job.player,pid.c_str(),sizeof(job.player)-1);
        if(!enqueueControl(job)) Serial.println("[CONTROL] previous queue full");
    },LV_EVENT_CLICKED,nullptr);

    lv_obj_t*x=B(content,LV_SYMBOL_PLAY,130,50);
    lv_obj_align(x,LV_ALIGN_TOP_MID,0,355);
    nowPlayButton=x;
    lv_obj_add_event_cb(x,[](lv_event_t*){
        if(!haveLatestStatus) return;
        ControlJob job;
        job.type=CONTROL_PLAY_PAUSE;
        job.pause=latestStatus.playing;
        strncpy(job.player,pid.c_str(),sizeof(job.player)-1);
        if(!enqueueControl(job)) Serial.println("[CONTROL] play/pause queue full");
    },LV_EVENT_CLICKED,nullptr);

    lv_obj_t*n=B(content,LV_SYMBOL_NEXT,80,50);
    lv_obj_align(n,LV_ALIGN_TOP_RIGHT,-25,355);
    lv_obj_add_event_cb(n,[](lv_event_t*){
        ControlJob job;
        job.type=CONTROL_NEXT;
        strncpy(job.player,pid.c_str(),sizeof(job.player)-1);
        if(!enqueueControl(job)) Serial.println("[CONTROL] next queue full");
    },LV_EVENT_CLICKED,nullptr);

    if(haveLatestStatus) ui_set_status(latestStatus);
    else {
        LyrionStatus initial;
        if(!pid.isEmpty() && C->getStatus(pid,initial)) ui_set_status(initial);
    }
}

void ui_init(LyrionClient*c){
    lyrion_liberation_sans_16_init();
    C=c;prefs.begin("lyrion",false);pid=prefs.isKey("player")?prefs.getString("player",""):"";pname=prefs.isKey("name")?prefs.getString("name",""):"";
    lv_obj_t*s=lv_screen_active();lv_obj_set_style_bg_color(s,lv_color_hex(0x101216),0);lv_obj_set_scrollable(s,false);lv_obj_set_scrollbar_mode(s,LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_text_font(s,&lyrion_liberation_sans_16,0);
    header=lv_obj_create(s);lv_obj_set_size(header,480,58);lv_obj_align(header,LV_ALIGN_TOP_MID,0,0);lv_obj_set_style_bg_color(header,lv_color_hex(0x101216),0);lv_obj_set_style_bg_opa(header,LV_OPA_COVER,0);lv_obj_set_style_border_width(header,0,0);lv_obj_set_style_text_color(header,lv_color_white(),0);
    content=lv_obj_create(s);lv_obj_set_size(content,480,422);lv_obj_align(content,LV_ALIGN_BOTTOM_MID,0,0);lv_obj_set_scrollable(content,false);lv_obj_set_scrollbar_mode(content,LV_SCROLLBAR_MODE_OFF);lv_obj_set_style_bg_color(content,lv_color_hex(0x101216),0);lv_obj_set_style_bg_opa(content,LV_OPA_COVER,0);lv_obj_set_style_border_width(content,0,0);lv_obj_set_style_text_color(content,lv_color_white(),0);
    coverJobQueue=xQueueCreate(1,sizeof(CoverJob));
    coverResultQueue=xQueueCreate(2,sizeof(CoverResult));
    controlQueue=xQueueCreate(6,sizeof(ControlJob));
    if(coverJobQueue&&coverResultQueue){
        if(xTaskCreatePinnedToCore(coverWorker,"cover-worker",12288,nullptr,1,&coverTask,0)!=pdPASS)
            Serial.println("[COVER] Task alloc FAIL");
    } else {
        Serial.println("[COVER] Queue alloc FAIL");
    }
    if(controlQueue){
        if(xTaskCreatePinnedToCore(controlWorker,"control-worker",6144,nullptr,2,&controlTask,0)!=pdPASS)
            Serial.println("[CONTROL] Task alloc FAIL");
    } else {
        Serial.println("[CONTROL] Queue alloc FAIL");
    }
    currentScreen=NavState{};navStack.clear();renderState(currentScreen);
}
void ui_set_players(const std::vector<LyrionPlayer>&p){
    bool found=false;for(auto&x:p)if(x.id==pid){pname=x.name;found=true;break;}
    if(found){prefs.putString("player",pid);prefs.putString("name",pname);if(!C->subscriptionConnected())C->startSubscription(pid);}
    else if(!p.empty()){for(auto&x:p)if(x.connected){pid=x.id;pname=x.name;haveLatestStatus=false;latestStatus=LyrionStatus{};prefs.putString("player",pid);prefs.putString("name",pname);C->startSubscription(pid);break;}}
}
void ui_set_connection(bool){ }
void ui_set_status(const LyrionStatus&s){
    if(!s.valid)return;latestStatus=s;haveLatestStatus=true;latestStatusMillis=millis();
    if(!nowTitle)return;
    lv_label_set_text(nowTitle,s.title.c_str());lv_label_set_text(nowArtist,s.artist.c_str());lv_label_set_text(nowAlbum,s.album.c_str());
    if(nowProgress&&s.duration>0){
        int total=(int)ceilf(s.duration);
        if(total<1) total=1;
        lv_slider_set_range(nowProgress,0,total);
        if(!userSeeking) lv_slider_set_value(nowProgress,(int)constrain((int)lround(s.elapsed),0,total),LV_ANIM_OFF);
    }
    if(nowTime&&!userSeeking){
        int sec=(int)lround(s.elapsed);
        int total=(int)lround(s.duration);
        char buf[32];
        snprintf(buf,sizeof(buf),"%d:%02d / %d:%02d",sec/60,sec%60,total/60,total%60);
        lv_label_set_text(nowTime,buf);
    }
    if(nowVol)lv_slider_set_value(nowVol,constrain(s.volume,0,100),LV_ANIM_OFF);
    if(nowVolValue)lv_label_set_text(nowVolValue,(String(constrain(s.volume,0,100))+" %").c_str());
    if(nowPlayButton){lv_obj_t*lab=lv_obj_get_child(nowPlayButton,0);if(lab)lv_label_set_text(lab,s.playing?LV_SYMBOL_PAUSE:LV_SYMBOL_PLAY);}
    requestCurrentCover(currentCoverKey(s));
}
void ui_tick(){
    processCoverResults();
    if(!nowTitle||!haveLatestStatus)return;
    if(latestStatus.duration<=0)return;
    float elapsed=latestStatus.elapsed;if(latestStatus.playing){elapsed+=(millis()-latestStatusMillis)/1000.0f;if(elapsed>latestStatus.duration)elapsed=latestStatus.duration;}
    if(userSeeking) return;
    if(nowProgress) lv_slider_set_value(nowProgress,(int)constrain((int)lround(elapsed),0,(int)ceilf(latestStatus.duration)),LV_ANIM_OFF);
    if(nowTime){
        int sec=(int)lround(elapsed);
        int total=(int)lround(latestStatus.duration);
        char buf[32];
        snprintf(buf,sizeof(buf),"%d:%02d / %d:%02d",sec/60,sec%60,total/60,total%60);
        lv_label_set_text(nowTime,buf);
    }
}
