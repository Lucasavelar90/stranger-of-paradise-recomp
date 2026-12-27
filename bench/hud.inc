static int hud(AHardwareBuffer *buf){
 AHardwareBuffer_Desc d;AHardwareBuffer_describe(buf,&d);
 if(d.width!=1280||d.height!=720)return 0;
 void *ptr=0;if(AHardwareBuffer_lock(buf,AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN,-1,NULL,&ptr)!=0||!ptr)return 0;
 int bright=0;
 for(int x=360;x<860;x+=10){
  int good=0;
  for(int y=55;y<=59;y++){
   unsigned char *p=(unsigned char*)ptr+4*(d.stride*y+x);
   if(p[0]>160 && p[1]>130 && p[2]<p[1]-60)good=1;
  }
  bright+=good;
 }
 AHardwareBuffer_unlock(buf,NULL);return bright>=40;
}
