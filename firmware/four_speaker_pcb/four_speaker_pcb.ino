/*
 * Grand Central M4 - 4 Speaker PCB (74HC4066 + 4x LM386N-4)
 * Yazan Sarhan, Project A, Technion ECE
 * ---------------------------------------------------------
 * Two independent signal generators, one per DAC:
 *   A0 feeds ch1 (SPKR) and ch4 (SPKR3)
 *   A1 feeds ch2 (SPKR1) and ch3 (SPKR2)
 * Each DAC has its own stimulus, frequency, amplitude, pulse, burst
 * and play-time settings. The 4066 picks which speakers hear them.
 * 384 kHz sample rate, 1024-pt sine table with linear interpolation.
 *
 * Board routing (from the schematic):
 *   A0 -> 1k/47n -> INPUT1 -> switch A (ctrl CNTRL1) -> U1 -> SPKR
 *                          -> switch D (ctrl CNTRL4) -> U4 -> SPKR3
 *   A1 -> 1k/47n -> INPUT2 -> switch B (ctrl CNTRL2) -> U3 -> SPKR1
 *                          -> switch C (ctrl CNTRL3) -> U2 -> SPKR2
 *   4066 pin 14 -> 3.3V, pin 7 -> GND
 *
 * Serial (115200 baud, newline):
 *   t0 / t1 / tb  choose which DAC the next settings go to
 *                 (t0 = A0, t1 = A1, tb = both; default both)
 *   s0 s1 s2      stimulus (sine / noise / noise pulse)
 *   f<Hz>         sine frequency        (10..20000, default 1000)
 *                 also sets the sine amplitude from the table below (auto)
 *   a<0..1>       sine amplitude        (overrides the auto value)
 *   auto1 / auto0 auto amplitude per frequency on / off (default on)
 *   n<0..1>       noise amplitude       (default 0.3)
 *   p<ms>         burst length          (default 50)
 *   r<ms>         burst period          (default 500)
 *                 = time from the START of one burst to the START of the next
 *   b<N>          number of bursts in s2, then silence (0 = forever)
 *   d<ms>         play time for s0 / s1, then silence (0 = forever)
 *   on1..on4      close that channel's switch
 *   off1..off4    open that channel's switch
 *   on            all 4 ON
 *   off / stop    all 4 OFF
 *   ?             show settings of both DACs
 *
 *   Replay: s, b, d restart the timing of the selected DAC(s).
 *   on1/on4 restart A0, on2/on3 restart A1, on restarts both.
 *   When a timed play ends, the board prints "done A0: ..." or "done A1: ...".
 *
 * All channels start OFF. Each channel turns itself off after 60 s on (safety).
 */

#include <Arduino.h>

const uint32_t SAMPLE_RATE = 384000;   // 192000 also works (clean up to 15 kHz)
// actual TC3 rate (120 MHz / integer divider)
const double SAMPLE_RATE_REAL = 120000000.0 / (double)(120000000UL / SAMPLE_RATE);

// ---- default sine amplitude per frequency ----
// Max clean amplitude, measured with all pots at max, 384 kHz.
// Between two points the lower value is used. Re-measure if a pot is moved.
const uint8_t AMP_N = 15;
const float ampFreq[AMP_N] = {   10,   20,    50,  100,  300,  500, 1000, 3000, 5000, 7000, 8000, 9000, 10000, 15000, 20000 };
const float ampMax [AMP_N] = { 0.30, 0.22, 0.175, 0.17, 0.17, 0.17, 0.17, 0.21, 0.28, 0.36, 0.40, 0.45,  0.48,  0.70,  0.80 };
bool autoAmp = true;

float maxAmpAt(float f){
  if(f <= ampFreq[0]) return ampMax[0];
  if(f >= ampFreq[AMP_N-1]) return ampMax[AMP_N-1];
  for(uint8_t i=1;i<AMP_N;i++){
    if(f == ampFreq[i]) return ampMax[i];
    if(f <  ampFreq[i]) return min(ampMax[i-1], ampMax[i]);
  }
  return ampMax[AMP_N-1];
}

// ---- 74HC4066 switch control ----
// Index 0..3 = CNTRL1..CNTRL4 (switch A, B, C, D)
const uint8_t       CTRL_PINS[4] = {2, 3, 4, 5};
const char*         CH_NAME[4]   = {"SPKR (A0)", "SPKR1 (A1)", "SPKR2 (A1)", "SPKR3 (A0)"};
const uint8_t       CH_DAC[4]    = {0, 1, 1, 0};   // which DAC feeds each channel
const unsigned long MAX_ON_MS    = 60000UL;        // 60 s safety auto-stop
bool                chOn[4]      = {false, false, false, false};
unsigned long       chOnTime[4]  = {0, 0, 0, 0};

void setCh(uint8_t i, bool on){
  digitalWrite(CTRL_PINS[i], on ? HIGH : LOW);
  chOn[i] = on; if(on) chOnTime[i] = millis();
  Serial.print("ch"); Serial.print(i+1); Serial.print(" ");
  Serial.print(CH_NAME[i]); Serial.println(on ? " ON" : " OFF");
}

// ---- one signal generator per DAC ----
struct Gen {
  volatile uint8_t  stimulus;
  volatile int32_t  sineAmpQ15, noiseAmpQ15;
  volatile uint32_t phaseAcc, phaseInc;
  volatile uint32_t rng;
  volatile uint32_t pulseOnSamples, pulsePerSamples, pulseCtr;
  volatile uint32_t burstMax, burstDone;
  volatile bool     burstFinished;
  volatile uint32_t playSamples, playCtr;
  volatile bool     playFinished;
  volatile bool     restartReq;
  // display values and "done" reporting (main loop only)
  float fFreq, fSine, fNoise, fPon, fPer, fPlay;
  bool  burstReported, playReported;
};
Gen g[2];

const uint16_t sineTable[1024] = {
  2048,2059,2071,2082,2093,2105,2116,2127,2138,2150,2161,2172,2184,2195,2206,2217,
  2229,2240,2251,2262,2274,2285,2296,2307,2318,2329,2341,2352,2363,2374,2385,2396,
  2407,2418,2430,2441,2452,2463,2474,2485,2496,2507,2518,2528,2539,2550,2561,2572,
  2583,2594,2604,2615,2626,2637,2647,2658,2669,2679,2690,2700,2711,2722,2732,2743,
  2753,2763,2774,2784,2795,2805,2815,2825,2836,2846,2856,2866,2876,2886,2896,2906,
  2916,2926,2936,2946,2956,2966,2976,2985,2995,3005,3014,3024,3034,3043,3053,3062,
  3072,3081,3090,3100,3109,3118,3127,3136,3145,3155,3164,3173,3181,3190,3199,3208,
  3217,3225,3234,3243,3251,3260,3268,3277,3285,3294,3302,3310,3318,3327,3335,3343,
  3351,3359,3367,3374,3382,3390,3398,3405,3413,3421,3428,3436,3443,3450,3458,3465,
  3472,3479,3486,3493,3500,3507,3514,3521,3528,3534,3541,3548,3554,3561,3567,3574,
  3580,3586,3592,3598,3604,3610,3616,3622,3628,3634,3640,3645,3651,3657,3662,3667,
  3673,3678,3683,3688,3694,3699,3704,3709,3713,3718,3723,3728,3732,3737,3741,3746,
  3750,3754,3759,3763,3767,3771,3775,3779,3783,3786,3790,3794,3797,3801,3804,3808,
  3811,3814,3817,3821,3824,3827,3829,3832,3835,3838,3840,3843,3846,3848,3850,3853,
  3855,3857,3859,3861,3863,3865,3867,3869,3870,3872,3874,3875,3876,3878,3879,3880,
  3881,3883,3884,3884,3885,3886,3887,3887,3888,3889,3889,3889,3890,3890,3890,3890,
  3890,3890,3890,3890,3890,3889,3889,3889,3888,3887,3887,3886,3885,3884,3884,3883,
  3881,3880,3879,3878,3876,3875,3874,3872,3870,3869,3867,3865,3863,3861,3859,3857,
  3855,3853,3850,3848,3846,3843,3840,3838,3835,3832,3829,3827,3824,3821,3817,3814,
  3811,3808,3804,3801,3797,3794,3790,3786,3783,3779,3775,3771,3767,3763,3759,3754,
  3750,3746,3741,3737,3732,3728,3723,3718,3713,3709,3704,3699,3694,3688,3683,3678,
  3673,3667,3662,3657,3651,3645,3640,3634,3628,3622,3616,3610,3604,3598,3592,3586,
  3580,3574,3567,3561,3554,3548,3541,3534,3528,3521,3514,3507,3500,3493,3486,3479,
  3472,3465,3458,3450,3443,3436,3428,3421,3413,3405,3398,3390,3382,3374,3367,3359,
  3351,3343,3335,3327,3318,3310,3302,3294,3285,3277,3268,3260,3251,3243,3234,3225,
  3217,3208,3199,3190,3181,3173,3164,3155,3145,3136,3127,3118,3109,3100,3090,3081,
  3072,3062,3053,3043,3034,3024,3014,3005,2995,2985,2976,2966,2956,2946,2936,2926,
  2916,2906,2896,2886,2876,2866,2856,2846,2836,2825,2815,2805,2795,2784,2774,2763,
  2753,2743,2732,2722,2711,2700,2690,2679,2669,2658,2647,2637,2626,2615,2604,2594,
  2583,2572,2561,2550,2539,2528,2518,2507,2496,2485,2474,2463,2452,2441,2430,2418,
  2407,2396,2385,2374,2363,2352,2341,2329,2318,2307,2296,2285,2274,2262,2251,2240,
  2229,2217,2206,2195,2184,2172,2161,2150,2138,2127,2116,2105,2093,2082,2071,2059,
  2048,2037,2025,2014,2003,1991,1980,1969,1958,1946,1935,1924,1912,1901,1890,1879,
  1867,1856,1845,1834,1822,1811,1800,1789,1778,1767,1755,1744,1733,1722,1711,1700,
  1689,1678,1666,1655,1644,1633,1622,1611,1600,1589,1578,1568,1557,1546,1535,1524,
  1513,1502,1492,1481,1470,1459,1449,1438,1427,1417,1406,1396,1385,1374,1364,1353,
  1343,1333,1322,1312,1301,1291,1281,1271,1260,1250,1240,1230,1220,1210,1200,1190,
  1180,1170,1160,1150,1140,1130,1120,1111,1101,1091,1082,1072,1062,1053,1043,1034,
  1024,1015,1006,996,987,978,969,960,951,941,932,923,915,906,897,888,
  879,871,862,853,845,836,828,819,811,802,794,786,778,769,761,753,
  745,737,729,722,714,706,698,691,683,675,668,660,653,646,638,631,
  624,617,610,603,596,589,582,575,568,562,555,548,542,535,529,522,
  516,510,504,498,492,486,480,474,468,462,456,451,445,439,434,429,
  423,418,413,408,402,397,392,387,383,378,373,368,364,359,355,350,
  346,342,337,333,329,325,321,317,313,310,306,302,299,295,292,288,
  285,282,279,275,272,269,267,264,261,258,256,253,250,248,246,243,
  241,239,237,235,233,231,229,227,226,224,222,221,220,218,217,216,
  215,213,212,212,211,210,209,209,208,207,207,207,206,206,206,206,
  206,206,206,206,206,207,207,207,208,209,209,210,211,212,212,213,
  215,216,217,218,220,221,222,224,226,227,229,231,233,235,237,239,
  241,243,246,248,250,253,256,258,261,264,267,269,272,275,279,282,
  285,288,292,295,299,302,306,310,313,317,321,325,329,333,337,342,
  346,350,355,359,364,368,373,378,383,387,392,397,402,408,413,418,
  423,429,434,439,445,451,456,462,468,474,480,486,492,498,504,510,
  516,522,529,535,542,548,555,562,568,575,582,589,596,603,610,617,
  624,631,638,646,653,660,668,675,683,691,698,706,714,722,729,737,
  745,753,761,769,778,786,794,802,811,819,828,836,845,853,862,871,
  879,888,897,906,915,923,932,941,951,960,969,978,987,996,1006,1015,
  1024,1034,1043,1053,1062,1072,1082,1091,1101,1111,1120,1130,1140,1150,1160,1170,
  1180,1190,1200,1210,1220,1230,1240,1250,1260,1271,1281,1291,1301,1312,1322,1333,
  1343,1353,1364,1374,1385,1396,1406,1417,1427,1438,1449,1459,1470,1481,1492,1502,
  1513,1524,1535,1546,1557,1568,1578,1589,1600,1611,1622,1633,1644,1655,1666,1678,
  1689,1700,1711,1722,1733,1744,1755,1767,1778,1789,1800,1811,1822,1834,1845,1856,
  1867,1879,1890,1901,1912,1924,1935,1946,1958,1969,1980,1991,2003,2014,2025,2037,
};
const uint8_t SH=32-10; const uint16_t MASK=1023;

// which DACs the next settings apply to (bit0 = A0, bit1 = A1)
uint8_t target = 3;

void restartGen(uint8_t k){
  g[k].burstReported=false; g[k].playReported=false;
  g[k].restartReq=true;                 // the ISR does the reset on its next sample
}
void restartTargets(){ for(uint8_t k=0;k<2;k++) if(target&(1<<k)) restartGen(k); }

void setSine(uint8_t k,float a){ if(a<0)a=0; if(a>1)a=1; g[k].fSine=a; g[k].sineAmpQ15=(int32_t)(a*32768.0); }
void setFreq(uint8_t k,float f){ if(f<10)f=10; if(f>20000)f=20000; g[k].fFreq=f;
  g[k].phaseInc=(uint32_t)(((double)f*4294967296.0)/SAMPLE_RATE_REAL+0.5);
  if(autoAmp) setSine(k, maxAmpAt(f)); }
void setNoise(uint8_t k,float a){ if(a<0)a=0; if(a>1)a=1; g[k].fNoise=a; g[k].noiseAmpQ15=(int32_t)(a*32768.0); }
void setPon(uint8_t k,float ms){ if(ms<1)ms=1; g[k].fPon=ms; g[k].pulseOnSamples=(uint32_t)((uint64_t)ms*SAMPLE_RATE/1000ULL); }
void setPer(uint8_t k,float ms){ if(ms<1)ms=1; g[k].fPer=ms; g[k].pulsePerSamples=(uint32_t)((uint64_t)ms*SAMPLE_RATE/1000ULL); }
void setBursts(uint8_t k,float v){ if(v<0)v=0; g[k].burstMax=(uint32_t)v; }
void setPlay(uint8_t k,float v){ if(v<0)v=0; g[k].fPlay=v; g[k].playSamples=(uint32_t)((uint64_t)v*SAMPLE_RATE/1000ULL); }

// one sample of generator k (0..4095); index argument, not Gen&,
// so the Arduino IDE prototypes compile
static inline uint16_t genSample(uint8_t k){
  Gen &G = g[k];
  if(G.restartReq){
    G.pulseCtr=0; G.burstDone=0; G.burstFinished=false;
    G.playCtr=0; G.playFinished=false; G.phaseAcc=0;   // sine starts at 0 (no click)
    G.restartReq=false;
  }
  uint8_t st=G.stimulus;

  // timed play for s0 / s1: after d<ms>, output silence
  if(st<2 && G.playSamples){
    if(G.playCtr>=G.playSamples) return 2048;
    G.playCtr++;
    if(G.playCtr>=G.playSamples) G.playFinished=true;
  }

  int32_t centered=0, amp=0;
  if(st==0){
    // linear interpolation between table points (c16 is x16)
    uint32_t pa=G.phaseAcc+G.phaseInc; G.phaseAcc=pa;
    uint32_t idx  = (pa>>SH)&MASK;
    int32_t  frac = (int32_t)((pa>>(SH-12))&0x0FFF);
    int32_t  v0   = (int32_t)sineTable[idx];
    int32_t  v1   = (int32_t)sineTable[(idx+1)&MASK];
    int32_t  c16  = ((v0-2048)<<4) + (((v1-v0)*frac)>>8);
    int32_t  o    = 2048 + ((c16*G.sineAmpQ15)>>19);
    if(o<0)o=0; if(o>4095)o=4095;
    return (uint16_t)o;
  }
  uint32_t x=G.rng; x^=x<<13; x^=x>>17; x^=x<<5; G.rng=x;
  if(st==1){
    centered=(int32_t)(x&0x0FFF)-2048; amp=G.noiseAmpQ15;
  } else {
    if(G.burstMax && G.burstDone>=G.burstMax) return 2048;   // done: silent
    uint32_t c=G.pulseCtr;
    if(c<G.pulseOnSamples){ centered=(int32_t)(x&0x0FFF)-2048; amp=G.noiseAmpQ15; }
    c++;
    if(c==G.pulseOnSamples){                 // a burst just ended
      G.burstDone++;
      if(G.burstMax && G.burstDone>=G.burstMax) G.burstFinished=true;
    }
    if(c>=G.pulsePerSamples) c=0;
    G.pulseCtr=c;
  }
  int32_t out=2048 + ((centered*amp)>>15);
  if(out<0)out=0; if(out>4095)out=4095;
  return (uint16_t)out;
}

void setupTimer(uint32_t sr){
  GCLK->PCHCTRL[TC3_GCLK_ID].reg = GCLK_PCHCTRL_GEN_GCLK0 | GCLK_PCHCTRL_CHEN;
  while(!(GCLK->PCHCTRL[TC3_GCLK_ID].reg & GCLK_PCHCTRL_CHEN));
  TC3->COUNT16.CTRLA.reg=TC_CTRLA_SWRST; while(TC3->COUNT16.SYNCBUSY.bit.SWRST);
  TC3->COUNT16.WAVE.reg=TC_WAVE_WAVEGEN_MFRQ;
  uint32_t cc=(120000000UL/sr)-1; TC3->COUNT16.CC[0].reg=(uint16_t)cc;
  while(TC3->COUNT16.SYNCBUSY.bit.CC0);
  TC3->COUNT16.INTENSET.reg=TC_INTENSET_MC0;
  NVIC_EnableIRQ(TC3_IRQn); NVIC_SetPriority(TC3_IRQn,0);
  TC3->COUNT16.CTRLA.bit.ENABLE=1; while(TC3->COUNT16.SYNCBUSY.bit.ENABLE);
}

void TC3_Handler(){
  if(!TC3->COUNT16.INTFLAG.bit.MC0) return;
  TC3->COUNT16.INTFLAG.reg=TC_INTFLAG_MC0;
  uint16_t v0=genSample(0);
  uint16_t v1=genSample(1);
  if(!DAC->SYNCBUSY.bit.DATA0) DAC->DATA[0].reg = v0;   // A0
  if(!DAC->SYNCBUSY.bit.DATA1) DAC->DATA[1].reg = v1;   // A1
}

const char* DAC_NAME[2] = {"A0", "A1"};

void printTarget(){
  Serial.print("[");
  if(target==3) Serial.print("A0+A1"); else Serial.print(DAC_NAME[target==1?0:1]);
  Serial.print("] ");
}

char buf[24]; uint8_t bi=0;
void handleLine(char* s){
  // word commands first (so "off" is not read as an 'o' command)
  if(strcmp(s,"on")==0){ for(uint8_t i=0;i<4;i++) setCh(i,true); restartGen(0); restartGen(1); return; }
  if(strcmp(s,"off")==0 || strcmp(s,"stop")==0){ for(uint8_t i=0;i<4;i++) setCh(i,false); return; }
  if(strncmp(s,"on",2)==0 && s[2]>='1' && s[2]<='4' && s[3]==0){
    uint8_t i=s[2]-'1'; setCh(i,true); restartGen(CH_DAC[i]); return; }
  if(strncmp(s,"off",3)==0 && s[3]>='1' && s[3]<='4' && s[4]==0){ setCh(s[3]-'1', false); return; }

  // target selection
  if(strcmp(s,"t0")==0){ target=1; Serial.println("settings -> A0 (ch1, ch4)"); return; }
  if(strcmp(s,"t1")==0){ target=2; Serial.println("settings -> A1 (ch2, ch3)"); return; }
  if(strcmp(s,"tb")==0){ target=3; Serial.println("settings -> A0 and A1"); return; }

  // auto amplitude
  if(strcmp(s,"auto1")==0){ autoAmp=true;
    for(uint8_t k=0;k<2;k++) if(target&(1<<k)) setSine(k, maxAmpAt(g[k].fFreq));
    Serial.println("auto amplitude ON"); return; }
  if(strcmp(s,"auto0")==0){ autoAmp=false; Serial.println("auto amplitude OFF"); return; }

  char c=s[0]; float v=atof(s+1);
  bool done=true;
  for(uint8_t k=0;k<2;k++){
    if(!(target&(1<<k))) continue;
    switch(c){
      case 's': g[k].stimulus=(uint8_t)v; restartGen(k); break;
      case 'f': setFreq(k,v);  break;
      case 'a': setSine(k,v);  break;
      case 'n': setNoise(k,v); break;
      case 'p': setPon(k,v);   break;
      case 'r': setPer(k,v);   break;
      case 'b': setBursts(k,v); restartGen(k); break;
      case 'd': setPlay(k,v);   restartGen(k); break;
      default: done=false;
    }
  }
  if(done && c!='?'){
    printTarget();
    switch(c){
      case 's': Serial.print("stimulus="); Serial.println((uint8_t)v); break;
      case 'f': { uint8_t k=(target&1)?0:1;
                Serial.print("freq="); Serial.print(g[k].fFreq);
                if(autoAmp){ Serial.print("  sineAmp="); Serial.print(g[k].fSine,3); } }
                Serial.println(); break;
      case 'a': Serial.print("sineAmp="); Serial.println(v); break;
      case 'n': Serial.print("noiseAmp="); Serial.println(v); break;
      case 'p': Serial.print("pulseOn ms="); Serial.println(v); break;
      case 'r': Serial.print("period ms="); Serial.println(v); break;
      case 'b': if(v<=0) Serial.println("bursts=forever"); else { Serial.print("bursts="); Serial.println((uint32_t)v); } break;
      case 'd': if(v<=0) Serial.println("play time=forever"); else { Serial.print("play time ms="); Serial.println(v); } break;
    }
    return;
  }
  if(c=='?'){
    Serial.println("--- settings ---");
    Serial.print("sample rate="); Serial.println(SAMPLE_RATE);
    Serial.print("auto amplitude="); Serial.println(autoAmp ? "ON" : "OFF");
    Serial.print("next settings go to: "); printTarget(); Serial.println();
    for(uint8_t k=0;k<2;k++){
      Serial.print("== "); Serial.print(DAC_NAME[k]);
      Serial.println(k==0 ? " (ch1, ch4) ==" : " (ch2, ch3) ==");
      Serial.print("stimulus="); Serial.println(g[k].stimulus);
      Serial.print("freq="); Serial.println(g[k].fFreq);
      Serial.print("sineAmp="); Serial.println(g[k].fSine,3);
      Serial.print("noiseAmp="); Serial.println(g[k].fNoise);
      Serial.print("pulseOn ms="); Serial.println(g[k].fPon);
      Serial.print("period ms="); Serial.println(g[k].fPer);
      Serial.print("bursts="); if(g[k].burstMax) Serial.println(g[k].burstMax); else Serial.println("forever");
      Serial.print("play time ms (s0/s1)="); if(g[k].playSamples) Serial.println(g[k].fPlay); else Serial.println("forever");
    }
    for(uint8_t i=0;i<4;i++){
      Serial.print("ch"); Serial.print(i+1); Serial.print(" "); Serial.print(CH_NAME[i]);
      Serial.println(chOn[i] ? " ON" : " OFF");
    }
  }
}

void setup(){
  for(uint8_t i=0;i<4;i++){
    pinMode(CTRL_PINS[i], OUTPUT);
    digitalWrite(CTRL_PINS[i], LOW);  // all silent at boot (fail-safe)
  }

  analogWriteResolution(12);
  analogWrite(A0, 2048);        // let the core configure DAC0, then we write registers
  analogWrite(A1, 2048);        // same for DAC1
  Serial.begin(115200);
  // USB serial interrupts at lower priority than the sample timer, so
  // heavy serial traffic can never delay a sample
#if defined(__SAMD51__)   // Grand Central M4
  NVIC_SetPriority(USB_0_IRQn, 2);
  NVIC_SetPriority(USB_1_IRQn, 2);
  NVIC_SetPriority(USB_2_IRQn, 2);
  NVIC_SetPriority(USB_3_IRQn, 2);
#endif
  for(uint8_t k=0;k<2;k++){
    g[k].stimulus=0; g[k].phaseAcc=0;
    g[k].rng = (k==0) ? 0x1234ABCD : 0x9E3779B9;   // independent noise per DAC
    g[k].burstMax=0; g[k].burstDone=0; g[k].burstFinished=false;
    g[k].playSamples=0; g[k].playCtr=0; g[k].playFinished=false;
    g[k].pulseCtr=0; g[k].restartReq=false; g[k].fPlay=0;
    g[k].burstReported=true; g[k].playReported=true;
    setFreq(k,1000); setNoise(k,0.3); setPon(k,50); setPer(k,500);
  }
  setupTimer(SAMPLE_RATE);
  Serial.println("Ready. Two DACs: A0 -> ch1, ch4 | A1 -> ch2, ch3");
  Serial.println("t0 / t1 / tb choose DAC, then s f a n p r b d, auto1 / auto0, ?=show");
  Serial.println("on1..on4 / off1..off4, on = all, off = all (start OFF)");
}

void loop(){
  for(uint8_t i=0;i<4;i++){
    if(chOn[i] && (millis()-chOnTime[i] > MAX_ON_MS)){
      Serial.print("safety timeout ch"); Serial.println(i+1);
      setCh(i, false);
    }
  }

  for(uint8_t k=0;k<2;k++){
    if(g[k].burstFinished && !g[k].burstReported && !g[k].restartReq){
      g[k].burstReported=true;
      Serial.print("done "); Serial.print(DAC_NAME[k]); Serial.print(": ");
      Serial.print(g[k].burstMax); Serial.println(" bursts played");
    }
    if(g[k].playFinished && !g[k].playReported && !g[k].restartReq){
      g[k].playReported=true;
      Serial.print("done "); Serial.print(DAC_NAME[k]); Serial.print(": played ");
      Serial.print(g[k].fPlay); Serial.println(" ms");
    }
  }

  while(Serial.available()){
    char c=Serial.read();
    if(c=='\n'||c=='\r'){ if(bi>0){ buf[bi]=0; handleLine(buf); bi=0; } }
    else if(bi<sizeof(buf)-1){ buf[bi++]=c; }
  }
}
