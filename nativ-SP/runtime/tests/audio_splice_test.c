#include <stdio.h>
#include <string.h>
#include "../ui/audio_splice.h"
static int fails; static void check(const char*n,int ok){printf("%s %s\n",ok?"ok  ":"FAIL",n); if(!ok)fails++;}
int main(void){
 int16_t tail[4]={10000,-10000,8000,-8000}, out[16];
 audio_splice_pad(out,8,2,tail,2);
 check("pad starts near tail level", out[0]>7000 && out[0]<10000);
 check("pad decays to near zero", out[14]>-600 && out[14]<600);
 int mono=1; for(int i=2;i<16;i+=2) if(out[i]>out[i-2]) mono=0;
 check("pad gain monotonic decay", mono);
 int16_t buf[8]; for(int i=0;i<8;i++)buf[i]=10000;
 audio_splice_fade_in(buf,4,2);
 check("fade-in starts low", buf[0]>0 && buf[0]<3000);
 check("fade-in rises", buf[6]>buf[0]);
 int16_t z[4]={1,1,1,1}; audio_splice_pad(z,2,2,0,0);
 check("no tail = silence", z[0]==0&&z[3]==0);
 if(fails){printf("%d FAILED\n",fails);return 1;} printf("all passed\n"); return 0;
}
