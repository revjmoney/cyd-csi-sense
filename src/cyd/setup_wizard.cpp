// S3NS3M31 / CYD-CSI-SENSE by JMSCNC. Copyright (C) 2026 Rev. J. Money / JMSCNC.
// SPDX-License-Identifier: GPL-3.0-or-later; keep attribution, see NOTICE.md.
#include "setup_wizard.h"
#include <Arduino.h>
#include <string.h>
#include "board.h"
#include "engine.h"
#include "perim_base.h"
using namespace csi;
namespace ui {
static Credentials draft;
static bool active=false, dirty=true, wasDown=false, editing=false;
static int page=0, field=0, keys=0;
static uint8_t mode=MODE_PERIMETER;
static app::UiTheme theme=app::THEME_COLOR;
static const char* error=nullptr;
static const char* labels[]={"Router SSID","Router password","Hotspot SSID","Hotspot password","Dashboard AP password","Perimeter passphrase"};
static char* value(int i) {
    switch(i){case 0:return draft.wifiSsid;case 1:return draft.wifiPass;case 2:return draft.hotspotSsid;case 3:return draft.hotspotPass;case 4:return draft.apPass;default:return draft.group;}
}
static bool hit(int x,int y,int a,int b,int w,int h){return x>=a&&x<a+w&&y>=b&&y<b+h;}
static void text(const char* s,int x,int y,uint16_t color=0xc638) {
    uiSurface().setTextDatum(textdatum_t::top_left);uiSurface().setTextColor(color,0);uiSurface().setFont(&fonts::Font2);uiSurface().drawString(s,x,y);
}
static void button(int x,int y,int w,int h,const char* s) {
    uiSurface().drawRoundRect(x,y,w,h,3,0xfc60);uiSurface().setTextDatum(textdatum_t::middle_center);
    uiSurface().setTextColor(0xfc60,0);uiSurface().setFont(&fonts::Font2);uiSurface().drawString(s,x+w/2,y+h/2);
}
void setupWizardOpen(){draft=credentials();mode=app::settings().mode;theme=app::perimTheme();page=0;active=true;dirty=true;editing=false;error=nullptr;}
static const char* keyboard(){
    if(keys==0)return "abcdefghijklmnopqrstuvwxyz0123456789 -_.";
    if(keys==1)return "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -_.";
    return "!@#$%^&*()[]{}<>?/\\|+=:;\"'`~,-_.0123456789";
}
static void draw(){
    uiSurface().fillScreen(0);
    text("S3NS3M31 - GUIDED SETUP",8,4,0xfc60);
    if(editing){
        text(labels[field],8,28);
        char visible[34];const char* v=value(field);size_t n=strlen(v);
        snprintf(visible,sizeof(visible),"%s",v+(n>30?n-30:0));text(visible,8,54);
        const char* k=keyboard();size_t len=strlen(k);
        for(int i=0;i<40&&i<(int)len;i++){char c[2]={k[i],0};button((i%10)*32,84+(i/10)*27,31,26,c[0]==' '?"_":c);}
        button(2,199,76,36,"CASE");button(82,199,76,36,"DEL");button(162,199,76,36,"CLEAR");button(242,199,76,36,"DONE");return;
    }
    if(page==0){
        text("Welcome. Ready with shared defaults.",8,34);
        text("First unit becomes control center.",8,60);
        text("Later units join the camp mesh.",8,86);
        text("Bare ESP32s use the web controls.",8,112);
        button(8,152,304,36,"WALK ME THROUGH");button(8,196,148,36,"USE DEFAULTS");button(164,196,148,36,"LATER");return;
    }
    if(page==1){text("1. Choose how to use this unit",8,34);button(8,76,304,44,mode==MODE_PERIMETER?"[CAMP MESH]":"CAMP MESH");button(8,132,304,44,mode==MODE_ROUTER?"[SOLO WIFI]":"SOLO WIFI");}
    if(page==2){text("2. Choose every CYD's display style",8,34);button(8,76,304,44,theme==app::THEME_COLOR?"[FULL COLOR]":"FULL COLOR");button(8,132,304,44,theme==app::THEME_RETRO?"[ANIMATED 1-BIT]":"ANIMATED 1-BIT");}
    if(page==3){
        text("3. Networks and all four passwords",8,30);
        for(int i=0;i<6;i++){char b[64];snprintf(b,sizeof(b),"%s: %s",labels[i],i==0||i==2?(*value(i)?value(i):"(optional)"):(*value(i)?"********":"(empty)"));button(4,54+i*23,312,22,b);}
    }
    if(page==4){text("4. Review and save",8,34);text(mode==MODE_PERIMETER?"Mode: CAMP / automatic election":"Mode: SOLO / passive WiFi sensing",8,66);text(theme==app::THEME_COLOR?"Displays: FULL COLOR":"Displays: ANIMATED 1-BIT",8,94);text("Set the same group on every node.",8,122);text("Save reboots; changed AP needs reconnect.",8,146);}
    if(error)text(error,4,180,0xf800);
    button(4,205,92,32,"BACK");button(102,205,92,32,"CANCEL");button(200,205,116,32,page==4?"SAVE & START":"NEXT");
}
static void save(){
    error=credentialsProblem(draft);if(error){page=3;return;}
    bool sourceChanged=strcmp(draft.wifiSsid,credentials().wifiSsid)||strcmp(draft.hotspotSsid,credentials().hotspotSsid)||mode!=app::settings().mode;
    draft.setupDone=true;
    if(!credentialsSave(draft)){error="Save failed - please retry";return;}
    if(sourceChanged)memset(app::settings().apBssid,0,6);
    app::perimSetTheme(theme);app::settings().mode=mode;settingsSave(app::settings());app::settingsApplyRestart();
}
static void editKey(int x,int y){
            char* v=value(field);size_t n=strlen(v),cap=field==0||field==2?32:64;
            if(y>=84&&y<192){int i=((y-84)/27)*10+x/32;const char* k=keyboard();if(i<(int)strlen(k)&&n<cap){v[n]=k[i];v[n+1]=0;}}
            else if(y>=199){if(x<80)keys=(keys+1)%3;else if(x<160){if(n)v[n-1]=0;}else if(x<240)v[0]=0;else editing=false;}

}
bool setupWizardLoop(){
    if(!active)return false;
    int x=0,y=0;bool down=boardTouch(x,y),tap=down&&!wasDown;wasDown=down;
    if(tap){dirty=true;error=nullptr;
        if(editing){editKey(x,y);        }else if(page==0){
            if(hit(x,y,8,152,304,36))page=1;
            else if(hit(x,y,8,196,148,36)){credentialsDefaults(draft);mode=MODE_PERIMETER;theme=app::THEME_COLOR;save();}
            else if(hit(x,y,164,196,148,36))active=false;
        }else if(y>=205){if(x<98)page--;else if(x<198)active=false;else if(page==4)save();else page++;}
        else if(page==1){if(y>=76&&y<120)mode=MODE_PERIMETER;else if(y>=132&&y<176)mode=MODE_ROUTER;}
        else if(page==2){if(y>=76&&y<120)theme=app::THEME_COLOR;else if(y>=132&&y<176)theme=app::THEME_RETRO;}
        else if(page==3&&y>=54&&y<192){field=(y-54)/23;if(field<6)editing=true;}
    }
    if(dirty&&active){draw();dirty=false;}
    return active;
}
}
