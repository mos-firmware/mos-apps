#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "mines.h"
#include "solitaire.h"
static unsigned long checks;
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); return 1; } } while (0)
static int mines_properties(void) {
 for (uint32_t seed=1; seed<=100; ++seed) for (int first=0; first<81; ++first) {
  mines_game g,h; MinesInit(&g,seed); MinesInit(&h,seed);
  CHECK(MinesOpen(&g,first)!=MINES_OPEN_MINE); MinesOpen(&h,first);
  CHECK(!memcmp(g.mine,h.mine,81)); CHECK(!g.mine[first]);
  int count=0; for (int i=0;i<81;++i) count+=g.mine[i]; CHECK(count==10);
  for (int y=0;y<9;++y) for(int x=0;x<9;++x) {
   int expected=0; for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx) {
    int nx=x+dx,ny=y+dy; if((dx||dy)&&nx>=0&&nx<9&&ny>=0&&ny<9) expected+=g.mine[ny*9+nx];
   }
   CHECK(g.adjacent[y*9+x]==expected);
  }
  /* Independent queue with enqueue-once membership: exact reachable first-open closure. */
  uint8_t expected[81]={0}; int queue[81],head=0,tail=0; expected[first]=1;queue[tail++]=first;
  while(head<tail) {int i=queue[head++]; if(g.adjacent[i])continue;
   for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){int x=i%9+dx,y=i/9+dy;
    if(x<0||x>=9||y<0||y>=9) { continue; }
    int n=y*9+x;
    if(!g.mine[n]&&!expected[n]) {expected[n]=1;queue[tail++]=n;}
   }
  }
  for(int i=0;i<81;++i) { if ((g.state[i]==MINES_STATE_REVEALED)!=(expected[i]!=0)) fprintf(stderr,"seed=%u first=%d mismatched_cell=%d\n",seed,first,i); CHECK((g.state[i]==MINES_STATE_REVEALED)==(expected[i]!=0)); }
  for(int i=0;i<81&&!g.over;++i)if(!g.mine[i])MinesOpen(&g,i);
  CHECK(g.won&&g.over&&g.revealed_count==71); CHECK(MinesOpen(&g,first)==MINES_OPEN_NONE);
 }
 mines_game f;MinesInit(&f,9);CHECK(MinesToggleFlag(&f,0));CHECK(MinesOpen(&f,0)==MINES_OPEN_NONE);
 CHECK(!f.mines_placed);CHECK(MinesToggleFlag(&f,0));CHECK(MinesOpen(&f,0)!=MINES_OPEN_MINE);
 CHECK(!MinesToggleFlag(&f,-1));CHECK(!MinesToggleFlag(&f,81));CHECK(MinesOpen(&f,-1)==MINES_OPEN_NONE);
 for(int i=0;i<81;++i)if(f.mine[i]){CHECK(MinesOpen(&f,i)==MINES_OPEN_MINE);break;}
 CHECK(f.over&&!f.won);CHECK(!MinesToggleFlag(&f,40));
 return 0;
}
static int solitaire_properties(void) {
 for(uint32_t seed=1;seed<=100;++seed){solitaire_game g;SolitaireInit(&g,seed);int seen[4][14]={{0}},total=0;
  CHECK(g.stock_len==24&&g.waste_len==0);for(int s=0;s<4;++s)CHECK(g.foundation[s]==0);
  for(int p=0;p<7;++p){CHECK(g.tableau_len[p]==p+1);for(int i=0;i<=p;++i){solitaire_card c=g.tableau[p][i];
   CHECK(c.suit<4&&c.rank>=1&&c.rank<=13);CHECK(c.face_up==(i==p));CHECK(!seen[c.suit][c.rank]++);++total;}}
  for(int i=0;i<24;++i){solitaire_card c=g.stock[i];CHECK(c.suit<4&&c.rank>=1&&c.rank<=13);CHECK(!c.face_up);CHECK(!seen[c.suit][c.rank]++);++total;}
  CHECK(total==52);solitaire_card first=g.stock[23];for(int i=0;i<24;++i)CHECK(SolitaireDraw(&g));
  CHECK(!g.stock_len&&g.waste_len==24);CHECK(SolitaireDraw(&g));CHECK(g.stock_len==24&&!g.waste_len);
  CHECK(SolitaireDraw(&g));CHECK(g.waste[0].rank==first.rank&&g.waste[0].suit==first.suit&&g.waste[0].face_up);
 }
 solitaire_game g;memset(&g,0,sizeof(g));g.tableau_len[0]=3;g.tableau[0][0]=(solitaire_card){0,8,false};g.tableau[0][1]=(solitaire_card){1,7,true};g.tableau[0][2]=(solitaire_card){0,6,true};
 g.tableau_len[1]=1;g.tableau[1][0]=(solitaire_card){2,8,true};CHECK(SolitaireMoveTableauToTableau(&g,0,1,1));
 CHECK(g.tableau_len[0]==1&&g.tableau[0][0].face_up&&g.tableau_len[1]==3);
 CHECK(!SolitaireMoveTableauToTableau(&g,1,0,2));CHECK(!SolitaireMoveTableauToTableau(&g,1,1,1));
 g.waste_len=1;g.waste[0]=(solitaire_card){1,1,true};CHECK(SolitaireMoveWasteToFoundation(&g));CHECK(g.foundation[1]==1&&!g.waste_len);
 g.waste_len=1;g.waste[0]=(solitaire_card){1,3,true};CHECK(!SolitaireMoveWasteToFoundation(&g));CHECK(g.waste_len==1&&g.foundation[1]==1);
 memset(&g,0,sizeof(g));for(int s=0;s<4;++s)g.foundation[s]=13;CHECK(SolitaireWon(&g));g.foundation[3]=12;CHECK(!SolitaireWon(&g));
 return 0;
}
int main(void){if(mines_properties()||solitaire_properties())return 1;printf("Games independent properties: %lu checks PASS\n",checks);return 0;}
