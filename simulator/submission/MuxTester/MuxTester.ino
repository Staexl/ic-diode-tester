/*
  Standalone Uno R3 / LM358 IC signature scanner. Serial 115200, newline.
  Use an isolated, unpowered DUT. No separate supply on the DUT.
  CD74HC4067: VCC/GND = tester 5V/GND, SIG = K, C0..C15 = pins 1..16.
  D2..D5 = S0..S3, D6 = active-low EN with external 10k pull-up to VCC.
  Keep the reference lead at the tester's positive rail on the chosen
  profile's common pin. Fit a local 100 nF bypass across MUX VCC/GND.
  D7 to GND via optional normally open button repeats the selected scan.
  D9 drives the original filter. A0 reads LM358 pin 7.
*/
#include <Arduino.h>
#include <avr/pgmspace.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

const uint8_t SELECT_PIN[4]={2,3,4,5}, EN_PIN=6, BUTTON_PIN=7, DRIVE_PIN=9;
const float VCC_V=5.10f, R1_OHM=324.0f;
const float FULL_MA=VCC_V*1000.0f*(2222.0f/22222.0f)/R1_OHM;
const float LOW_MA=0.05f, PROBE_MA=0.65f, VOC_V=2.28f;
const uint16_t OPEN_MV=3000, COMMON_MV=250;
float ronOhm=70.0f; // Starting estimate only. Override with "ron <ohms>".
struct Profile {char name[7];uint8_t n;uint8_t cv[16];};
const Profile profiles[] PROGMEM={
  {"lm393",8,{59,69,69,0,69,69,59,66}},
  {"lm351",8,{32,57,57,0,32,72,56,255}},
  {"7404",14,{63,68,63,68,63,69,0,69,63,69,63,69,63,57}},
  {"7402",14,{64,174,173,64,174,75,0,75,174,65,173,174,65,59}},
  {"7421",14,{59,59,255,59,59,67,0,67,59,59,255,59,59,60}},
  {"7495",14,{63,63,63,63,62,63,0,62,62,66,66,66,66,57}},
  {"74191",16,{63,68,68,63,63,68,68,0,63,63,63,68,68,63,63,56}},
  {"4013",14,{86,86,73,73,73,73,0,73,73,73,73,84,85,61}}
};
const uint8_t NPROFILES=sizeof(profiles)/sizeof(profiles[0]);
Profile selected;
bool chosen=false, aborted=false;
uint16_t readings[16], adcMv[16], driveUa[16];
char line[32];
uint8_t used=0;
bool overflowed=false;

void driveOff(){
  TCCR1A &= ~_BV(COM1A1);
  digitalWrite(DRIVE_PIN,LOW);
}
void isolate(){
  digitalWrite(EN_PIN,HIGH);
  driveOff();
}
void selectChannel(uint8_t address){
  isolate();
  delay(30);
  for(uint8_t bit=0;bit<4;bit++) digitalWrite(SELECT_PIN[bit],(address>>bit)&1);
  delayMicroseconds(10);
  digitalWrite(EN_PIN,LOW);
}
bool cancelled(){
  // During a scan any non-newline serial input stops the sequence.
  while(Serial.available()>0){
    int c=Serial.read();
    if(c!='\r'&&c!='\n'&&c!=' '){isolate();aborted=true;}
  }
  return aborted;
}
float readStep(uint8_t slot,float target){
  if(cancelled())return 0;
  uint16_t ticks=(uint16_t)lroundf(target*4096.0f/FULL_MA);
  if(ticks<1||ticks>4096){isolate();aborted=true;return 0;}
  OCR1A=ticks-1;
  TCCR1A|=_BV(COM1A1);
  delay(30);
  analogRead(A0);
  uint32_t acc=0;
  for(uint8_t k=0;k<64;k++)acc+=analogRead(A0);
  const float raw=acc*(VCC_V/(64.0f*1024.0f));
  adcMv[slot]=(uint16_t)lroundf(raw*1000.0f);
  const float drive=ticks*FULL_MA/4096.0f;
  driveUa[slot]=(uint16_t)lroundf(drive*1000.0f);
  if(raw>=3.0f)return raw;
  const float pathMA=drive+(VCC_V*0.5f-raw)/100.0f;
  return fmaxf(0.0f,raw-pathMA*ronOhm/1000.0f);
}
float measurePin(uint8_t slot){
  float lo=LOW_MA,hi=PROBE_MA;
  float v=readStep(slot,lo);
  if(aborted||v>=3.0f||v<0.25f)return v;
  v=readStep(slot,hi);
  if(aborted||v<0.75f)return v;
  const float meterK=(VOC_V-0.63f)/(PROBE_MA+(VCC_V*0.5f-0.63f)/100.0f);
  for(uint8_t j=0;j<6;j++){
    float mid=(lo+hi)*0.5f;
    v=readStep(slot,mid);
    if(aborted)return 0;
    if(v>=3.0f||v+(mid+(VCC_V*0.5f-v)/100.0f)*meterK>VOC_V)hi=mid;
    else lo=mid;
  }
  return readStep(slot,lo);
}
int16_t offsetMv(){
  int16_t d[16];uint8_t n=0;
  for(uint8_t i=0;i<selected.n;i++){
    uint16_t r=selected.cv[i]*10U,x=readings[i];
    if(r<COMMON_MV||r>1000||x>=OPEN_MV||x<COMMON_MV)continue;
    int16_t delta=(int16_t)x-(int16_t)r;
    uint8_t k=n++;
    while(k&&d[k-1]>delta){d[k]=d[k-1];k--;}
    d[k]=delta;
  }
  if(!n)return 0;
  return (d[(n-1)/2]+d[n/2])/2;
}
bool matches(uint8_t i,int16_t off){
  const uint16_t x=readings[i],r=selected.cv[i]*10U;
  if(selected.cv[i]==255||x>=OPEN_MV)return selected.cv[i]==255&&x>=OPEN_MV;
  if(r<COMMON_MV||x<COMMON_MV)return r<COMMON_MV&&x<COMMON_MV;
  return abs((int16_t)x-(int16_t)r-off)<=(r>1000?150:50);
}
void scan(){
  isolate();
  if(!chosen){Serial.println(F("# Select a profile first, e.g. scan lm393"));return;}
  aborted=false;
  Serial.print(F("# scanning "));Serial.println(selected.name);
  for(uint8_t i=0;i<selected.n;i++){
    if(cancelled())break;
    selectChannel(i);
    float v=measurePin(i);
    isolate();
    if(cancelled())break;
    readings[i]=(uint16_t)lroundf(v*1000.0f);
    Serial.print(F("# C"));Serial.print(i);Serial.print(F(" pin "));Serial.print(i+1);
    Serial.print(F(" "));if(readings[i]>=OPEN_MV)Serial.println(F("OL"));else Serial.println(v,3);
  }
  isolate();
  if(aborted){Serial.println(F("# stopped"));return;}
  int16_t off=offsetMv();uint8_t good=0;
  Serial.println(F("pin,channel,drive_uA,raw_mV,corrected_mV,ref_mV,match"));
  for(uint8_t i=0;i<selected.n;i++){
    bool pass=matches(i,off);good+=pass;
    Serial.print(i+1);Serial.print(F(",C"));Serial.print(i);Serial.print(',');
    Serial.print(driveUa[i]);Serial.print(',');Serial.print(adcMv[i]);Serial.print(',');
    if(readings[i]>=OPEN_MV)Serial.print(F("OL"));else Serial.print(readings[i]);
    Serial.print(',');
    if(selected.cv[i]==255)Serial.print(F("OL"));else Serial.print(10U*selected.cv[i]);
    Serial.println(pass?F(",yes"):F(",no"));
  }
  Serial.print(F("# offset_mV "));Serial.println(off);
  Serial.print(good==selected.n?F("# MATCH "):F("# MISMATCH "));
  Serial.print(good);Serial.print('/');Serial.println(selected.n);
}
void command(char *s){
  for(char *p=s;*p;p++)if(*p>='A'&&*p<='Z')*p+='a'-'A';
  if(!strcmp(s,"scan")){scan();return;}
  if(!strncmp(s,"scan ",5)){
    chosen=false;
    for(uint8_t i=0;i<NPROFILES;i++){
      memcpy_P(&selected,&profiles[i],sizeof(selected));
      if(strcmp(s+5,selected.name)==0){chosen=true;scan();return;}
    }
    Serial.println(F("# Unknown profile"));return;
  }
  if(!strncmp(s,"ron ",4)){
    char *end;float x=strtod(s+4,&end);
    if(end!=s+4&&!*end&&x>=0&&x<=250){ronOhm=x;Serial.print(F("# ron ohm "));Serial.println(x,1);}
    else Serial.println(F("# Expected ron 0..250"));
    return;
  }
  Serial.println(F("# scan lm393 | lm351 | 7404 | 7402 | 7421 | 7495 | 74191 | 4013"));
  Serial.println(F("# scan repeats; q stops during scan; ron 70 sets estimated switch resistance"));
}
void setup(){
  digitalWrite(EN_PIN,HIGH);pinMode(EN_PIN,OUTPUT);
  for(uint8_t i=0;i<4;i++){pinMode(SELECT_PIN[i],OUTPUT);digitalWrite(SELECT_PIN[i],LOW);}
  pinMode(BUTTON_PIN,INPUT_PULLUP);
  pinMode(DRIVE_PIN,OUTPUT);digitalWrite(DRIVE_PIN,LOW);
  TCCR1A=0;TCCR1B=0;TCNT1=0;ICR1=4095;OCR1A=0;
  TCCR1A=_BV(WGM11);TCCR1B=_BV(WGM13)|_BV(WGM12)|_BV(CS10);
  isolate();Serial.begin(115200);
  Serial.println(F("# Ready. Wire the reference first. Type scan lm393 or help."));
}
void loop(){
  static bool lastButton=HIGH;
  bool button=digitalRead(BUTTON_PIN);
  if(button==LOW&&lastButton==HIGH){delay(25);if(digitalRead(BUTTON_PIN)==LOW)scan();}
  lastButton=button;
  while(Serial.available()>0){
    char c=Serial.read();
    if(c=='\r'||c=='\n'){
      line[used]=0;
      if(overflowed)Serial.println(F("# Command too long"));
      else if(used)command(line);
      used=0;overflowed=false;
    }else if(used<sizeof(line)-1)line[used++]=c;
    else overflowed=true;
  }
}
