#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <esp_random.h>
#include <lvgl.h>
#include "jolly_rgb_mood.h"
#include "edge_expression.h"
#include <esp_timer.h>

// Face geometry and expression timing adapted from the user's Keychain Buddy sketch.
class NimoFace {

    uint8_t* pixels_ = nullptr;
    bool listening_ = false;
    float speaking_mouth_ = 0.f;
    float mouth_target_ = 0.f;
    float targetX=0,targetY=0;
    uint32_t nextLook=0, blinkUntil=0, angryUntil=0,dizzyUntil=0,moodStarted=0;
    int faceMood=1;
    template<typename T> static T min(T a,T b) { return std::min(a,b); }
    template<typename T> static T max(T a,T b) { return std::max(a,b); }
    template<typename T,typename L,typename H> static T constrain(T v,L lo,H hi) { return std::clamp(v,static_cast<T>(lo),static_cast<T>(hi)); }
    static long random(long high) { return high > 0 ? esp_random() % high : 0; }
    static long random(long low,long high) { return low + random(high-low); }
    void pixel(int x,int y,bool on=true) { if(x<0||x>=128||y<0||y>=64)return; pixels_[y*128+x]=on ? 0 : 255; }
    void box(int x,int y,int w,int h,bool on=true){for(int j=max(0,y);j<min(64,y+h);j++)for(int i=max(0,x);i<min(128,x+w);i++)pixel(i,j,on);}
    void line(int x0,int y0,int x1,int y1){int dx=abs(x1-x0),sx=x0<x1?1:-1,dy=-abs(y1-y0),sy=y0<y1?1:-1,e=dx+dy;for(;;){pixel(x0,y0);if(x0==x1&&y0==y1)break;int e2=2*e;if(e2>=dy){e+=dy;x0+=sx;}if(e2<=dx){e+=dx;y0+=sy;}}}
    inline static constexpr uint8_t font[][5]={
{0,0,0,0,0},{0,0,95,0,0},{0,7,0,7,0},{20,127,20,127,20},{36,42,127,42,18},{35,19,8,100,98},{54,73,85,34,80},{0,5,3,0,0},{0,28,34,65,0},{0,65,34,28,0},{20,8,62,8,20},{8,8,62,8,8},{0,80,48,0,0},{8,8,8,8,8},{0,96,96,0,0},{32,16,8,4,2},
{62,81,73,69,62},{0,66,127,64,0},{66,97,81,73,70},{33,65,69,75,49},{24,20,18,127,16},{39,69,69,69,57},{60,74,73,73,48},{1,113,9,5,3},{54,73,73,73,54},{6,73,73,41,30},{0,54,54,0,0},{0,86,54,0,0},{8,20,34,65,0},{20,20,20,20,20},{0,65,34,20,8},{2,1,81,9,6},{50,73,121,65,62},
{126,17,17,17,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},{127,73,73,73,65},{127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},{0,65,127,65,0},{32,64,65,63,1},{127,8,20,34,65},{127,64,64,64,64},{127,2,12,2,127},{127,4,8,16,127},{62,65,65,65,62},{127,9,9,9,6},{62,65,81,33,94},{127,9,25,41,70},{70,73,73,73,49},{1,1,127,1,1},{63,64,64,64,63},{31,32,64,32,31},{63,64,56,64,63},{99,20,8,20,99},{7,8,112,8,7},{97,81,73,69,67},{0,127,65,65,0},{2,4,8,16,32},{0,65,65,127,0},{4,2,1,2,4},{64,64,64,64,64}};

    void textAt(int x,int y,const char* s,int scale=1){for(;*s;s++){char c=*s;if(c>='a'&&c<='z')c-=32;if(c<32||c>95)c='?';for(int i=0;i<5;i++)for(int j=0;j<7;j++)if(font[c-32][i]&(1<<j))box(x+i*scale,y+j*scale,scale,scale);x+=6*scale;}}
    void circle(int cx,int cy,int r){int x=r,y=0,e=1-r;while(x>=y){pixel(cx+x,cy+y);pixel(cx+y,cy+x);pixel(cx-y,cy+x);pixel(cx-x,cy+y);pixel(cx-x,cy-y);pixel(cx-y,cy-x);pixel(cx+y,cy-x);pixel(cx+x,cy-y);y++;if(e<0)e+=2*y+1;else{x--;e+=2*(y-x)+1;}}}
struct NimoEye {float x,y,w,h,tx,ty,tw,th,px,py,tpx,tpy,vx,vy,vw,vh,vpx,vpy;};
NimoEye eyeL={22,18,32,32,22,18,32,32,0,0,0,0},eyeR={74,18,32,32,74,18,32,32,0,0,0,0};
void fillRound(int x,int y,int w,int h,int r,bool on=true){if(w<1||h<1)return;r=min(r,min(w,h)/2);for(int yy=0;yy<h;yy++)for(int xx=0;xx<w;xx++){int dx=xx<r?r-xx-1:xx>=w-r?xx-(w-r):0,dy=yy<r?r-yy-1:yy>=h-r?yy-(h-r):0;if(dx*dx+dy*dy<=r*r)pixel(x+xx,y+yy,on);}}
void fillDisc(int x,int y,int r,bool on=true){for(int yy=-r;yy<=r;yy++)for(int xx=-r;xx<=r;xx++)if(xx*xx+yy*yy<=r*r)pixel(x+xx,y+yy,on);}
void drawBall(int cx,int cy){
 static const int8_t outer[9]={1,2,3,4,4,4,3,2,1};
 static const int8_t inner[9]={-1,-1,1,2,2,2,1,-1,-1};
 for(int row=0;row<9;row++)for(int x=-outer[row];x<=outer[row];x++)
  if(abs(x)>inner[row])pixel(cx+x,cy-4+row);
}
void easeEye(float &value,float goal,float seconds,float dt){value+=(goal-value)*(1.f-expf(-dt/seconds));}
void eyeUpdate(NimoEye &e,float dt){
 easeEye(e.x,e.tx,.10f,dt);easeEye(e.y,e.ty,.10f,dt);
 easeEye(e.w,e.tw,.12f,dt);easeEye(e.h,e.th,.055f,dt);
 easeEye(e.px,e.tpx,.10f,dt);easeEye(e.py,e.tpy,.10f,dt);
}
float shapeHappy=0,shapeSleepy=0,shapeSad=0,shapeAngry=0;
void drawNimoEye(NimoEye &e,bool left,int mood,uint32_t now){int x=e.x,y=e.y,w=max(2,(int)e.w),h=max(2,(int)e.h);if(mood==9){
  int cx=x+w/2,cy=y+h/2,r=min(w,h)/2;fillDisc(cx,cy,r);
  float phase=now*.035f;int orbit=max(1,r-6);
  int dx=(int)lroundf(cosf(phase)*orbit),dy=(int)lroundf(sinf(phase)*orbit);
  fillDisc(cx+dx,cy+dy,4,false);fillDisc(cx-dx,cy-dy,3,false);
  return;
 }fillRound(x,y,w,h,8);int pw=max(1,(int)(w/(listening_?1.55f:2.2f))),ph=max(1,(int)(h/(listening_?1.55f:2.2f)));int px=constrain(x+w/2+(int)e.px-pw/2,x,x+w-pw),py=constrain(y+h/2+(int)e.py-ph/2,y,y+h-ph);fillRound(px,py,pw,ph,4,false);if(w>15&&h>15)fillDisc(px+pw-4,py+4,2);int bottom=(int)lroundf(10*shapeHappy);if(bottom>0)box(x,y+h-bottom,w,bottom,false);int top=(int)lroundf(h*.5f*shapeSleepy);if(top>0)box(x,y,w,top,false);if(shapeAngry>.01f&&h>8){
 for(int u=0;u<w;u++){float inward=left?u/(float)max(1,w-1):(w-1-u)/(float)max(1,w-1);int cut=(int)lroundf(inward*7.f*shapeAngry);if(cut>0)box(x+u,y,1,min(cut,h),false);}
 }float brow=shapeSad*(1.f-shapeAngry);int thick=(int)lroundf(8.f*brow);if(thick>0){bool angry=shapeAngry>=shapeSad;for(int i=0;i<thick;i++){int a=angry==left?0:5;int b=5-a;for(int u=0;u<w;u++)pixel(x+u,y+i+(int)((a+(b-a)*u/(float)max(1,w-1))*brow),false);}}if(shapeAngry>0.12f&&h>12){int slope=(int)lroundf(4*shapeAngry);for(int i=0;i<2;i++){if(left)line(x+3,y-8+i,x+w-4,y-8+slope+i);else line(x+3,y-8+slope+i,x+w-4,y-8+i);}}}
void drawNimoFace(float dt,uint32_t now){
 bool dizzy=!listening_ && (now<dizzyUntil || faceMood==9),angry=!dizzy&&now<angryUntil;int reaction=jolly_edge_expression.load();
 if(reaction==2 && esp_timer_get_time()/1000 >= jolly_relief_until_ms.load()) { int expected=2; jolly_edge_expression.compare_exchange_strong(expected,0); reaction=jolly_edge_expression.load(); }
 int mood=reaction==1 ? 5 : reaction==2 ? 1 : listening_ ? 0 : dizzy?9:angry?4:faceMood;
 if(reaction) { dizzy=false; angry=false; }
 jolly_rgb_mood.store(mood, std::memory_order_relaxed);
 if(now>=nextLook){targetX=random(-6,7);targetY=random(-5,6);const int moods[]={0,1,2,3,5,6,7,8,9,10,11,12,13,14,15,16};static uint32_t expressionCount=0;expressionCount++;if(expressionCount==4)faceMood=4;else if(expressionCount>4&&random(16)==0)faceMood=4;else faceMood=moods[random(16)];moodStarted=now;nextLook=now+(faceMood==16?5000:random(3000,6001));}
 float expressionBlend=1.f-expf(-dt/.13f);
 shapeHappy+=((mood==1||mood==7||mood==10||mood==12||mood==13?1.f:0.f)-shapeHappy)*expressionBlend;
 shapeSleepy+=((mood==3?1.f:0.f)-shapeSleepy)*expressionBlend;
 shapeSad+=((mood==5||mood==16?1.f:0.f)-shapeSad)*expressionBlend;
 shapeAngry+=((mood==4?1.f:0.f)-shapeAngry)*expressionBlend;
 if(!listening_ && !blinkUntil && random(1000)<(int)(dt*200)){blinkUntil=now+150;}if(blinkUntil&&now>=blinkUntil)blinkUntil=0;
 
 float roll=0, pitch=0; float xp=constrain(targetX,-8.f,8.f),yp=constrain(targetY,-8.f,8.f);
 for(NimoEye *e:{&eyeL,&eyeR}){
 bool left=e==&eyeL;float eyeHeight=reaction==1 ? 38.f : listening_ ? 36.f : 32.f;
 if(!listening_ && mood==10&&left&&now-moodStarted<650)eyeHeight=4; 
 else if(mood==11)eyeHeight=left?27:37; 
 else if(mood==12)eyeHeight=36; 
 else if(mood==13)eyeHeight=29; 
 else if(mood==14)eyeHeight=left?23:33; 
 else if(mood==15)eyeHeight=left?18:25; 
 else if(mood==16)eyeHeight=25; 
 e->th=blinkUntil?2:eyeHeight;e->tpx=constrain(xp+(mood==14?3.f:0.f),-8.f,8.f);e->tpy=constrain(yp+(mood==13?4.f:mood==15?-3.f:mood==16?4.f:0.f),-8.f,8.f);
 e->tx=(left?22:74)+constrain(pitch/15.f,-3.f,3.f);
 e->ty=18+(32-eyeHeight)*.5f+(mood==16?-4.f:0.f)+constrain(roll/15.f,-3.f,3.f);
 eyeUpdate(*e,dt);
 if(reaction==2) {
  // Closed, smiling eyes give the relief a clearly different silhouette.
  int cx=(int)lroundf(e->x+e->w/2), cy=(int)lroundf(e->y+e->h/2);
  for(int i=-11;i<=11;i++) { int y=cy+(i*i)/32; pixel(cx+i,y); pixel(cx+i,y+1); }
 } else {
  drawNimoEye(*e,left,mood,now);
  if(reaction==1) {
   // Raised inner brows and surprise marks make the danger immediately readable.
   int x=(int)e->x,y=(int)e->y;
   for(int j=0;j<2;j++) {
    if(left) line(x+2,y-4+j,x+(int)e->w-3,y-9+j);
    else line(x+2,y-9+j,x+(int)e->w-3,y-4+j);
   }
  }
 }
}
 if(mood==16){
  
  for(NimoEye *e:{&eyeL,&eyeR}){
   int tearX=(int)lroundf(e->x+e->w/2);uint32_t offset=e==&eyeL?0:270;
   float phase=((now-moodStarted+offset)%1050)/1050.f;
   int origin=constrain((int)lroundf(e->y+25),0,58);
   if(phase<.22f){pixel(tearX,origin);if(phase>.12f)pixel(tearX,origin+1);}
   else{
    float fall=(phase-.22f)/.78f;float travel=fall*fall*15.f;
    int y=constrain(origin+(int)lroundf(travel),0,61);
    int tail=max(origin,y-5);line(tearX,tail,tearX,y-1);
    fillDisc(tearX,y,2);pixel(tearX,y-3);
   }
  }
 }
 // A little sweat drop accompanies the relieved expression.
 if(reaction==1){ line(8,18,8,27); fillDisc(8,32,1); line(119,18,119,27); fillDisc(119,32,1); }
 if(reaction==2){ int dropY=8+(int)((now/160)%7); line(115,dropY-4,111,dropY+2); line(115,dropY-4,119,dropY+2); fillDisc(115,dropY+3,4); }
 int mouthX=(int)lroundf((eyeL.x+eyeL.w/2+eyeR.x+eyeR.w/2)/2)-2;
 int mouthY=54;
 speaking_mouth_ += (mouth_target_ - speaking_mouth_) * (1.f - expf(-dt / .065f));
 if(speaking_mouth_ > .12f){
  int height = constrain((int)lroundf(2.f + speaking_mouth_ * 6.f), 2, 8);
  fillRound(mouthX-5, mouthY-height/2, 11, height, height/2);
 } else if(reaction==1){
  // A wide open mouth reads as a startled gasp.
  fillRound(mouthX-4,mouthY-4,9,8,4); fillRound(mouthX-2,mouthY-2,5,4,2,false);
 } else if(reaction==2){
  // Broad smiling mouth for the short phew moment.
  for(int i=-9;i<=9;i++){ int y=mouthY-3+(81-i*i)/22; pixel(mouthX+i,y); pixel(mouthX+i,y+1); }
 } else if(dizzy){
  for(int i=-8;i<=8;i++)pixel(mouthX+i,mouthY+(int)(sinf(i*.8f+now*.03f)*3));
  int twinkle=(now/180)%2;for(int sx:{5,122}){int sy=8+twinkle;line(sx-3,sy,sx+3,sy);line(sx,sy-3,sx,sy+3);}
 }
 else if(angry){for(int i=-6;i<=6;i++)pixel(mouthX+i,mouthY-2+i*i/16);}
 else if(mood==4){for(int i=-6;i<=6;i++)pixel(mouthX+i,mouthY-2+i*i/16);}
 else if(mood==2)circle(mouthX,mouthY,3);
 else {float curve=shapeSad-shapeHappy;for(int i=-6;i<=6;i++)pixel(mouthX+i,mouthY+(int)lroundf(curve*i*i/16.f));}
}

public:
    void RenderClock(uint8_t* pixels, const char* clock, const char* day, const char* suffix, int wifi_level) {
        pixels_=pixels; memset(pixels_,255,8192);
        if (wifi_level > 0) { box(6,8,2,2); }
        if (wifi_level >= 2) { line(3,6,5,4); line(5,4,8,4); line(8,4,10,6); }
        if (wifi_level >= 3) { line(1,4,4,1); line(4,1,9,1); line(9,1,12,4); }
        if (wifi_level == 0) { line(1,1,11,10); line(1,10,11,1); }
        textAt(19,15,clock,3); textAt(111,2,suffix); textAt((128-(int)strlen(day)*6)/2,51,day);
    }
    void Render(uint8_t* pixels, uint32_t now, float dt, bool listening, float mouth_level) {
        pixels_ = pixels; listening_ = listening; memset(pixels_,255,8192);
        mouth_target_ = constrain(mouth_level, 0.f, 1.f);
        if(listening_) blinkUntil=0;
        drawNimoFace(dt,now);
    }
};
