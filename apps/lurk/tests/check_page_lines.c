/* Actual layout walker: every Pages line must fit wholly in one viewport. */
#include <stdio.h>
#include <string.h>
#include "../app.c"
static unsigned checks,failures,lines;
static uint32_t hash;
static int32_t test_wrap(void*h,const void*f,const char*t,int32_t width,int32_t* offsets,int32_t cap){
 (void)h;(void)f;(void)width;int32_t n=(int32_t)((strlen(t)+11)/12);if(n>cap)n=cap;
 for(int32_t i=0;i<n;i++){ offsets[i]=i*12; }
 return n;
}
static void inspect(void*ctx,const char*t,const void*f,int32_t x,int32_t y,int32_t h,int comment,bool meta){
 (void)ctx;(void)f;(void)x;(void)comment;(void)meta;checks++;lines++;
 if(y<0||y%g_content_h+4+h>g_content_h)failures++;
 for(const unsigned char*p=(const unsigned char*)t;*p;p++){hash^=*p;hash*=16777619u;}
}
int main(void){
 struct mos_api table={.text_wrap=test_wrap};g_api=&table;g_state.reading_mode=0;
 static lurk_thread_t thread;strcpy(thread.post.title,"A pagination fixture");strcpy(thread.post.author,"reader");strcpy(thread.post.subreddit,"books");
 for(unsigned i=0;i<sizeof(thread.post.body)-1;i++)thread.post.body[i]=(char)('a'+i%26);
 thread.comment_count=2;
 for(int i=0;i<2;i++){thread.comments[i].depth=(uint8_t)(i+1);strcpy(thread.comments[i].author,"writer");strcpy(thread.comments[i].body,"A final comment spans several deterministic wrapped lines without splitting a glyph row.");}
 const int heights[]={77,153,382,1060};uint32_t expected_hash=0;unsigned expected_lines=0;
 for(unsigned i=0;i<4;i++){
  g_content_h=heights[i];hash=2166136261u;lines=0;int total=0;lurk_walk_thread(&thread,684,0,inspect,NULL,&total);
  if(!i){expected_hash=hash;expected_lines=lines;}else if(hash!=expected_hash||lines!=expected_lines)failures++;
  if(total<=0||lines<100)failures++;
 }
 printf("Lurk whole-line pagination: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
