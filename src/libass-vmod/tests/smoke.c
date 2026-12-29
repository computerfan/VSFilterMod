#include "libass-vmod.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REQUIRE(cond) do { if (!(cond)) { fprintf(stderr,"failed at %d: %s\n",__LINE__,#cond); return 1; } } while(0)
#define HEADER "[Script Info]\nScriptType: v4.00+\nVmoeASS: 1.1\nPlayResX: 320\nPlayResY: 180\n" \
               "ScaledBorderAndShadow: yes\n[V4+ Styles]\n" \
               "Style: Default,Arial,44,&H00FFFFFF,&H00000000,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,0,0,5,0,0,0,1\n" \
               "[Events]\n"
#define DRAW "{\\p1\\an7\\move(10,30,110,30,0,2000)\\1vc(&H0000FF&,&H00FF00&,&HFF0000&,&HFFFFFF&)\\bord4\\blur2}m 0 0 l 160 0 160 80 0 80"
#define W 320
#define H 180
#define S (4*W+7)
#define FRAME(t,f,m) vmod_render(ctx,t,a,sizeof(a),W,H,S,f,m,&rect)
#define AT(x,y) (a+((y)*S+(x)*4))

static unsigned char a[S*H], b[S*H];

int main(int argc, char** argv)
{
    const char file[] = HEADER "Dialogue: 0,0:00:01.00,0:00:03.00,Default,,0,0,0,," DRAW "\n";
    const char packet[] = "0,0,Default,,0,0,0,," DRAW;
    VmodRect rect = {0};
    Vmod* ctx=vmod_create();
    REQUIRE(ctx && vmod_version());
    VmodTrackInfo info;
    REQUIRE(vmod_track_info(ctx,NULL)==VMOD_INVALID);
    REQUIRE(vmod_track_info(ctx,&info)==VMOD_NOT_LOADED);
    REQUIRE(FRAME(1000,0,0)==VMOD_NOT_LOADED);
    REQUIRE(vmod_load(ctx,file,sizeof(file)-1)==0);
    REQUIRE(vmod_load(ctx,"\xc0\xaf",2)==VMOD_INVALID);
    REQUIRE(vmod_load(ctx,"not a script",12)==VMOD_BAD_SCRIPT);
    REQUIRE(vmod_track_info(ctx,&info)==VMOD_OK && info.play_res_x==W && info.play_res_y==H);
    REQUIRE(info.event_count==1 && info.end_ms==3000);
    REQUIRE(vmod_add_png(ctx,"bad.png","123",3)==VMOD_BAD_ATTACHMENT);
    REQUIRE(vmod_add_font(ctx,"bad.ttf","123",3)==VMOD_BAD_ATTACHMENT);
    REQUIRE(vmod_set_video(ctx,24,0)==0);
    memset(a,0x5a,sizeof(a));
    REQUIRE(vmod_render(ctx,1500,a,sizeof(a)-8,W,H,S,0,0,&rect)==VMOD_INVALID);
    REQUIRE(a[0]==0x5a && a[sizeof(a)-1]==0x5a);
    REQUIRE(FRAME(1500,VMOD_RGBA,VMOD_OVERLAY)==VMOD_OK);
    REQUIRE(rect.left<35 && rect.right>194 && rect.top<30 && rect.bottom>109);
    REQUIRE(AT(43,38)[0]>180 && AT(43,38)[2]<80 && AT(43,38)[3]==255);
    REQUIRE(AT(188,38)[1]>160 && AT(188,38)[0]<80);
    REQUIRE(AT(0,0)[3]==0 && AT(0,0)[0]==0);
    for(int y=0; y<H; ++y) for(int i=4*W; i<S; ++i) REQUIRE(a[S*y+i]==0x5a);
    memcpy(b,a,sizeof(a));
    const uint8_t* region=NULL;
    REQUIRE(vmod_render_region(ctx,1500,W,H,VMOD_RGBA,&rect,&region)==0 && region);
    for(int y=rect.top; y<rect.bottom; ++y)
    {
        int pitch=4*(rect.right-rect.left);
        REQUIRE(!memcmp(AT(rect.left,y),region+(y-rect.top)*pitch,pitch));
    }
    REQUIRE(vmod_render_region(ctx,3100,W,H,VMOD_RGBA,&rect,&region)==0 && !region && !rect.right);
    REQUIRE(vmod_render_region(ctx,1500,W,H,VMOD_RGBA,NULL,&region)==VMOD_INVALID);
    REQUIRE(FRAME(2250,VMOD_BGRA,0)==0 && memcmp(a,b,sizeof(a)));
    REQUIRE(FRAME(3000,0,0)==0 && !rect.right && !rect.bottom);
    REQUIRE(FRAME(1500,0,0)==0 && !memcmp(a,b,sizeof(a)));
    REQUIRE(vmod_load(ctx,HEADER,sizeof(HEADER)-1)==0);
    REQUIRE(vmod_track_info(ctx,&info)==VMOD_OK && !info.event_count && !info.end_ms);
    REQUIRE(vmod_push(ctx,packet,sizeof(packet)-1,1000,3000)==0);
    REQUIRE(vmod_track_info(ctx,&info)==VMOD_OK && info.event_count==1 && info.end_ms==3000);
    REQUIRE(vmod_push(ctx,packet,2,1000,3000)==VMOD_BAD_SCRIPT);
    REQUIRE(FRAME(1500,0,0)==0 && !memcmp(a,b,sizeof(a)));
    REQUIRE(vmod_discard(ctx,2000)==0 && FRAME(1500,0,0)==0 && !memcmp(a,b,sizeof(a)));
    REQUIRE(vmod_discard(ctx,3000)==0 && FRAME(1500,0,0)==0 && !rect.right);
    REQUIRE(vmod_track_info(ctx,&info)==VMOD_OK && !info.event_count && !info.end_ms);
    memset(a,0x5a,sizeof(a));
    REQUIRE(FRAME(1500,VMOD_BGRA,VMOD_ON_VIDEO)==0 && AT(0,0)[0]==0x5a && AT(1,1)[3]==255);
    if(argc>1)
    {
        const char text[]="2,1,Default,,0,0,0,,{\\stagger(pop,30,60,10)\\bord2}Hello, world";
        FILE* fp=fopen(argv[1],"rb");
        REQUIRE(fp && !fseek(fp,0,SEEK_END));
        long n=ftell(fp);
        REQUIRE(n>0 && n<100000000 && !fseek(fp,0,SEEK_SET));
        unsigned char* bytes=(unsigned char*)malloc(n);
        REQUIRE(bytes && fread(bytes,1,n,fp)==(size_t)n);
        fclose(fp);
        REQUIRE(vmod_add_font(ctx,"Arial.ttf",bytes,n)==0);
        free(bytes);
        REQUIRE(vmod_set_default_font(ctx,"Arial")==0);
        REQUIRE(vmod_push(ctx,text,sizeof(text)-1,0,3000)==0);
        REQUIRE(FRAME(1300,0,0)==0 && rect.right>160);
        unsigned ink=0;
        for(int y=0; y<H; ++y) for(int x=0; x<W; ++x) ink+=AT(x,y)[3];
        REQUIRE(ink>30000);
        printf("text alpha sum %u\n",ink);
        REQUIRE(vmod_discard(ctx,-1)==0 && FRAME(1300,0,0)==0 && !rect.right);
    }
    printf("libass-vmod %s: ok\n",vmod_version());
    vmod_destroy(ctx);
    vmod_destroy(NULL);
    return 0;
}
