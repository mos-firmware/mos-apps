/* Independent real-file persistence/fault regression; no in-memory writer stub. */
#include "../../../mos/sdk/host/mock_host.h"
#include "../app.c"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
static bool reject_rename, short_write;
static unsigned live_removals, checks;
#define REQUIRE(x) do { ++checks; if (!(x)) { fprintf(stderr,"SAVE FAIL %d: %s\n",__LINE__,#x); return 1; } } while (0)
static void* real_open(void* host,const char* path,uint32_t flags) {
    (void)host; const char* mode=(flags&MOS_FILE_WRITE)?"r+b":"rb";
    if(flags&MOS_FILE_TRUNCATE)mode="w+b";
    FILE* file=fopen(path,mode);
    if(!file&&(flags&MOS_FILE_CREATE))file=fopen(path,"w+b");
    return file;
}
static int32_t real_write(void* host,void* file,const void* data,uint32_t bytes) {
    (void)host; if(short_write)return bytes?((int32_t)bytes-1):0;
    return (int32_t)fwrite(data,1,bytes,(FILE*)file);
}
static int32_t real_read(void* host,void* file,void* data,uint32_t bytes) {
    (void)host;return (int32_t)fread(data,1,bytes,(FILE*)file);
}
static int64_t real_size(void* host,void* file) {
    (void)host;FILE* f=file;long at=ftell(f);if(at<0||fseek(f,0,SEEK_END))return -1;
    long size=ftell(f);if(fseek(f,at,SEEK_SET))return -1;return size;
}
static void real_close(void* host,void* file){(void)host;fclose((FILE*)file);}
static mos_result_t real_remove(void* host,const char* path){(void)host;if(!strcmp(path,"saved.txt"))++live_removals;return remove(path)==0?MOS_OK:MOS_ERR_IO;}
static mos_result_t real_rename(void* host,const char* from,const char* to){(void)host;if(reject_rename)return MOS_ERR_IO;return rename(from,to)==0?MOS_OK:MOS_ERR_IO;}
static bool unavailable_setting_get(void* host,const char* key,char* out,uint32_t bytes) {
    (void)host;(void)key;if(out&&bytes)out[0]=0;return false;
}
static bool unavailable_setting_set(void* host,const char* key,const char* value) {
    (void)host;(void)key;(void)value;return false;
}
static bool content_is(const char* path,const char* expected){FILE*f=fopen(path,"rb");if(!f)return false;char text[256]={0};size_t n=fread(text,1,sizeof(text)-1,f);bool ok=!ferror(f)&&n==strlen(expected)&&!memcmp(text,expected,n);fclose(f);return ok;}
int main(int argc,char** argv){
    if(argc!=2||chdir(argv[1]))return 2;
    MockInit(684,1216,0,"en-US");struct mos_api* table=MockApi();api=table;
    table->file_open=real_open;table->file_write=real_write;table->file_read=real_read;
    table->file_size=real_size;table->file_close=real_close;table->file_remove=real_remove;table->file_rename=real_rename;
    REQUIRE(WriteTextFile("saved.txt","old complete save"));
    reject_rename=true;REQUIRE(!WriteTextFile("saved.txt","replacement"));
    REQUIRE(content_is("saved.txt","old complete save"));REQUIRE(live_removals==0);
    reject_rename=false;REQUIRE(WriteTextFile("saved.txt","replacement"));REQUIRE(content_is("saved.txt","replacement"));
    short_write=true;REQUIRE(!WriteTextFile("saved.txt","partial data"));REQUIRE(content_is("saved.txt","replacement"));REQUIRE(live_removals==0);short_write=false;
    /* Saved bytes, not the generic mock's no-op writer or mirrored settings. */
    table->setting_get=unavailable_setting_get;table->setting_set=unavailable_setting_set;
    g_solitaire_wins=17;SolitaireSaveStats();REQUIRE(content_is("solitaire.stats","mos-games-solitaire 1\nwins 17\n"));
    g_solitaire_wins=0;SolitaireLoadStats();REQUIRE(g_solitaire_wins==17);
    g_mines_wins=9;g_mines_losses=3;MinesSaveStats();REQUIRE(content_is("mines.stats","mos-games-mines 1\nwins 9\nlosses 3\n"));
    g_mines_wins=0;g_mines_losses=0;MinesLoadStats();REQUIRE(g_mines_wins==9&&g_mines_losses==3);
    printf("Games real-file/fault persistence: %u checks PASS\n",checks);return 0;
}
