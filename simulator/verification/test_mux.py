"""Run the actual MuxTester sketch against synthetic ADC and GPIO signals. Requires g++."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess, json
root=Path(__file__).resolve().parents[1]
sketch=root/'submission/MuxTester/MuxTester.ino'
profiles=json.loads((root/'support/bench-data.json').read_text())['lib']
cases=[]
for name,values in profiles.items():
    values=','.join('3.8' if v is None else str(v) for v in values)
    cases.append('scenario("'+name.lower()+'",{'+values+'});')
mock=r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <iostream>
#include <vector>
#include <string>
#include <sstream>
#include <cstring>
using namespace std;
#define PROGMEM
#define memcpy_P memcpy
#define F(x) x
#define HIGH 1
#define LOW 0
#define OUTPUT 1
#define INPUT_PULLUP 2
#define A0 14
#define COM1A1 7
#define WGM11 1
#define WGM13 4
#define WGM12 3
#define CS10 0
#define _BV(n) (1u<<(n))
uint8_t TCCR1A,TCCR1B;
uint16_t ICR1, TCNT1, OCR1A;
int gpio[20], abortAt=-1;
unsigned long nowUs=0,lastSwitch=0;
vector<double> inputV;
vector<int> visits;
struct Port {
 string rx;
 ostringstream tx;
 void begin(int baud){assert(baud==115200);}
 int available(){return rx.size();}
 int read(){int c=rx[0];rx.erase(0,1);return c;}
 void print(uint8_t v){tx<<int(v);}
 template<class T>void print(T v){tx<<v;}
 template<class T>void println(T v){print(v);tx<<"\n";}
 void println(float v,int digits){tx<<v<<"\n";}
}Serial;
void pinMode(int pin,int mode){if(mode==INPUT_PULLUP)gpio[pin]=HIGH;}
void delay(unsigned long ms){nowUs+=1000*ms;}
void delayMicroseconds(unsigned long us){nowUs+=us;}
int digitalRead(int pin){return gpio[pin];}
int channel(){return gpio[2]+2*gpio[3]+4*gpio[4]+8*gpio[5];}
void digitalWrite(int pin,int value){
 if(pin>=2&&pin<=5){
  assert(gpio[6]==HIGH);
  assert(!(TCCR1A&_BV(COM1A1)));
 }
 if(pin==6&&value==LOW){
  assert(gpio[6]==HIGH);
  assert(channel()==(int)visits.size());
  assert(channel()<(int)inputV.size());
  lastSwitch=nowUs;visits.push_back(channel());
 }
 gpio[pin]=value;
}
int analogRead(int pin){
 assert(pin==A0&&gpio[6]==LOW&&(TCCR1A&_BV(COM1A1)));
 assert(nowUs-lastSwitch>=30000);
 assert(ICR1==4095&&OCR1A<4096);
 if(channel()==abortAt)Serial.rx="q\n";
 double i=(OCR1A+1)*1.573932/4096;
 double voltage=inputV.at(channel());
 double raw=(voltage+0.070*(i+0.0255))/(1+0.070/100);
 return min(1023,int(round(raw*1024/5.1)));
}
"""
runner=r"""
void isolated(){assert(gpio[6]==HIGH&&!(TCCR1A&_BV(COM1A1)));}
void send(string text){
 Serial.tx.str("");visits.clear();Serial.rx=text+"\r\n";loop();isolated();
}
void scenario(string name,vector<double> data){
 inputV=data;
 send("scan "+name);
 string n=to_string(data.size());
 assert(visits.size()==data.size());
 assert(Serial.tx.str().find("# MATCH "+n+"/"+n)!=string::npos);
 cout<<name<<" "<<n<<"/"<<n<<" OK\n";
}
int main(){
 setup();isolated();
 send("scan");assert(visits.empty());
 CASES
 inputV={.593,.691,.691,0,.691,.691,.588,.658};
 send("scan LM393");assert(Serial.tx.str().find("# MATCH 8/8")!=string::npos);
 inputV[1]=3.8;send("scan");assert(Serial.tx.str().find("# MISMATCH 7/8")!=string::npos);
 inputV[1]=0;send("scan");assert(Serial.tx.str().find("# MISMATCH 7/8")!=string::npos);
 abortAt=2;send("scan");assert(visits.size()==3&&aborted);abortAt=-1;
 send("ron 63");assert(ronOhm==63);send("ron 999");assert(ronOhm==63);
 visits.clear();gpio[7]=LOW;loop();loop();assert(visits.size()==8);isolated();gpio[7]=HIGH;loop();
 send("scan wrong");assert(visits.empty()&&!chosen);
 cout<<"PASS: GPIO order, settling, ADC sampling, open, short, abort, button, resistance and invalid command\n";
}
"""
with TemporaryDirectory(dir=root/'verification') as temp:
    path=Path(temp)
    (path/'avr').mkdir()
    (path/'avr/pgmspace.h').write_text('')
    (path/'Arduino.h').write_text(mock)
    (path/'test.cpp').write_text('#include "'+sketch.as_posix()+'"\n'+runner.replace('CASES','\n'.join(cases)))
    binary=path/'test.exe'
    subprocess.run(['g++','-std=c++11','-O1','-I',str(path),str(path/'test.cpp'),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True,timeout=20)
