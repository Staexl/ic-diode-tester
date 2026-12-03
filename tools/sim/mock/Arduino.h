// Minimal Arduino API mock for running the sketch on a PC against a circuit model.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>
#include <string>
#include <deque>
typedef bool boolean;
#define DEC 10
#define OUTPUT 1
#define INPUT 0
#define INPUT_PULLUP 2
#define LOW 0
#define HIGH 1
#define A0 14
#define A1 15
#define A2 16
#define A3 17
#define _BV(b) (1u << (b))
// AVR flash access: plain memory on a PC
#define PROGMEM
#define pgm_read_byte(a) (*(const uint8_t *)(a))
#define pgm_read_ptr(a) ((const void *)*(a))
#define strlen_P strlen
#define memcpy_P memcpy
// ATmega328P Timer1 bit positions
#define COM1A1 7
#define COM1A0 6
#define WGM11 1
#define WGM10 0
#define WGM13 4
#define WGM12 3
#define CS12 2
#define CS11 1
#define CS10 0
extern volatile uint8_t TCCR1A, TCCR1B;
extern volatile uint16_t TCNT1, ICR1, OCR1A;
// ADC registers, for code that parks the sample capacitor on an internal channel (14 = 1.1 V, 15 = GND)
#define REFS0 6
#define ADSC 6
extern volatile uint8_t ADMUX;
struct SimAdcsra {                      // writing ADSC runs a conversion at once; ADSC always reads back clear
  uint8_t v = 0;
  SimAdcsra &operator|=(unsigned b);
  operator unsigned() const { return v; }
};
extern SimAdcsra ADCSRA;
class __FlashStringHelper;
#define F(s) (reinterpret_cast<const __FlashStringHelper *>(s))
void pinMode(uint8_t, uint8_t);
void digitalWrite(uint8_t, uint8_t);
int analogRead(uint8_t);
void delay(unsigned long);
unsigned long millis();
bool simFetchLine(std::deque<char> &rx);  // sim_main.cpp: next stdin line into rx (blocks), false at EOF
struct SimSerial {
  std::deque<char> rx;
  void begin(unsigned long) {}
  // Like a UART that is never empty for long: when the firmware has read everything, the next stdin
  // line arrives. That lets interactive commands (debug, live, scan) wait for input as on the board.
  int available() {
    if (rx.empty()) { fflush(stdout); if (!simFetchLine(rx)) exit(0); }
    return (int)rx.size();
  }
  int read() { if (rx.empty()) return -1; char c = rx.front(); rx.pop_front(); return (unsigned char)c; }
  size_t write(char c) { fputc(c, stdout); return 1; }
  size_t print(const char *s) { fputs(s, stdout); return strlen(s); }
  size_t print(const __FlashStringHelper *s) { return print(reinterpret_cast<const char *>(s)); }
  size_t print(char c) { return write(c); }
  size_t print(unsigned char v, int = DEC) { return printf("%u", (unsigned)v); }
  size_t print(int v, int = DEC) { return printf("%d", v); }
  size_t print(unsigned v, int = DEC) { return printf("%u", v); }
  size_t print(long v, int = DEC) { return printf("%ld", v); }
  size_t print(unsigned long v, int = DEC) { return printf("%lu", v); }
  size_t print(double number, int digits = 2) {      // Arduino Print::printFloat (float precision)
    float x = (float)number;
    if (isnan(x)) return print("nan");
    if (isinf(x)) return print("inf");
    size_t n = 0;
    if (x < 0) { n += print('-'); x = -x; }
    float rounding = 0.5f; for (int i = 0; i < digits; i++) rounding /= 10.0f;
    x += rounding;
    unsigned long ip = (unsigned long)x; float rem = x - (float)ip;
    n += print(ip);
    if (digits > 0) n += print('.');
    while (digits-- > 0) { rem *= 10.0f; unsigned d = (unsigned)rem; n += print(d); rem -= d; }
    return n;
  }
  size_t println() { fputs("\r\n", stdout); fflush(stdout); return 2; }
  template <class T> size_t println(T v) { size_t n = print(v); return n + println(); }
  template <class T> size_t println(T v, int d) { size_t n = print(v, d); return n + println(); }
};
extern SimSerial Serial;
