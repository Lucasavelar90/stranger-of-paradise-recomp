#include "../mix.h"
#include <assert.h>
int main(void) {
    float a,b;
    for(int n=3;n<=8;n++) for(int c=0;c<n;c++){
        float in[8]={0};in[c]=1;
        float out[2]={0};mix_bus(in,n,out,2,1);
        assert(out[0]+out[1]>0);
        if(n==8){
            stereo_port(in,&a,&b);printf("%d = %.3f %.3f\n",c,a,b);
            if(c==2||c==3) assert(a==b&&a>0);
            else if(c%2)assert(a==0&&b>0);
            else assert(b==0&&a>0);
        }
    }
    for(int j=0;j<256;j++){
        float s[8];for(int k=0;k<8;k++)s[k]=((1<<k)&j)?32767:-32768;
        stereo_port(s,&a,&b);assert(isfinite(a)&&isfinite(b)&&fabsf(a)<=32767&&fabsf(b)<=32767);
    }
    puts("PASS stereo and channel routing");
}
