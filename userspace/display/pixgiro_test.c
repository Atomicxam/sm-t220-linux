/* compara la composición con y sin pixgiro, bit a bit, y mide tiempo */
#include <pixman.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static double ms(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
int main(int c,char**v){ enum{W=800,H=1340}; srand(7); unsigned long h=1469598103934665603ul;
 for(int k=0;k<8;k++){ int sw=H-40*(k&3), sh=W-24*(k&3); uint32_t*s=malloc(sw*sh*4),*d=malloc(W*H*4); for(int i=0;i<sw*sh;i++){unsigned a=rand()&255;s[i]=a<<24|(rand()%(a+1))<<16|(rand()%(a+1))<<8|(rand()%(a+1));} for(int i=0;i<W*H;i++)d[i]=rand()|0xff000000;
  pixman_image_t*S=pixman_image_create_bits(PIXMAN_a8r8g8b8,sw,sh,s,sw*4),*D=pixman_image_create_bits(PIXMAN_x8r8g8b8,W,H,d,W*4);
  pixman_transform_t t; pixman_transform_init_identity(&t); t.matrix[0][0]=t.matrix[1][1]=0;
  if(k&4){t.matrix[0][1]=pixman_fixed_1;t.matrix[1][0]=-pixman_fixed_1;t.matrix[1][2]=pixman_int_to_fixed(sh);} else {t.matrix[0][1]=-pixman_fixed_1;t.matrix[1][0]=pixman_fixed_1;t.matrix[0][2]=pixman_int_to_fixed(sw);}
  pixman_image_set_transform(S,&t); pixman_image_set_filter(S,PIXMAN_FILTER_BILINEAR,NULL,0);
  pixman_region32_t r; pixman_region32_init_rect(&r,13*(k&1),7*(k&1),W-29*(k&1),H-31*(k&1)); pixman_image_set_clip_region32(D,&r);
  double a=ms(); for(int n=0;n<3;n++) pixman_image_composite32((k&2)?PIXMAN_OP_SRC:PIXMAN_OP_OVER,S,NULL,D,0,0,0,0,3*(k&3),5*(k&3),sh,sw); a=(ms()-a)/3;
  for(int i=0;i<W*H;i++){h^=d[i]&0xffffff;h*=1099511628211ul;} fprintf(stderr,"caso %d %.1f ms\n",k,a); pixman_image_unref(S);pixman_image_unref(D);free(s);free(d);} printf("%016lx\n",h); }
