/* Exercise the production scheduler with fake register-level I/O. */
#include <assert.h>
#include <string.h>
#include <stdio.h>
#define TOF_HOST_TEST
typedef unsigned GPIO_TypeDef;
#include "../stm32/App/tof.c"
enum { WARM, BUSY, LOST_IRQ, DISCONNECTED, NO_ECHO };
static int scenario, latched;
static void recover_bus(sensor_t *s){(void)s;}
static int read8(sensor_t *s,uint16_t reg,uint8_t *v){
 int work=s==sensors;
 if(work && scenario==DISCONNECTED)return 0;
 *v=0;
 if(reg==0)*v=0xb4;
 if(reg==0x4d)*v=(uint8_t)(work && (scenario==BUSY || latched)?0:work && scenario==NO_ECHO?0x71:1);
 if(reg==0x4f)*v=(uint8_t)(work && scenario==LOST_IRQ?0:4);
 if(reg==0x62)*v=(uint8_t)(work && latched?99:40);
 return 1;
}
static int write8(sensor_t *s,uint16_t reg,uint8_t v){
 if(reg==0x18){assert(shot==NO_SHOT);assert(v==1);}
 if(s==sensors && reg==0x15 && v==7)latched=0;
 return 1;
}
int main(void){
 int expected[]={0,257,257,256,7};
 for(scenario=WARM;scenario<=NO_ECHO;scenario++){
  memset(sensors,0,sizeof sensors);
  latched=1;shot=NO_SHOT;cursor=0;
  for(uint32_t t=1000;t<8500;t++){
   unsigned i;int16_t mm,status;uint16_t seq;
   tof_tick(t);
   if(tof_report(t,&i,&mm,&status,&seq) && seq){
    assert(status==(i?0:expected[scenario]));
    assert(mm==(status?-1:120));
   }
   if(t>1600)for(i=1;i<3;i++)assert(t-sensors[i].stamp<200 && sensors[i].seq);
  }
  assert(sensors[0].seq && sensors[0].status==expected[scenario]);
  assert(sensors[1].seq>100 && sensors[2].seq>100);
  printf("case %d: samples %d/%d/%d\n",scenario,sensors[0].seq,sensors[1].seq,sensors[2].seq);
 }
 return 0;
}
