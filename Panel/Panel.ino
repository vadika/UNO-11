#include <Arduino_LED_Matrix.h>
#include "Link.h"
ArduinoLEDMatrix matrix;
panel::Decoder decoder;
uint32_t lastFrame;
bool linked=false, matrixReady;
void setup(){
  pinMode(21,OUTPUT);
  digitalWrite(21,LOW); // USB stays with the S3
  matrixReady=matrix.begin();
  Serial2.begin(115200);
}
void loop(){
  uint32_t now=millis();
  while(Serial2.available()){
    if(!decoder.push(Serial2.read()))continue;
    const uint8_t *p=decoder.b+2;
    uint32_t frame[3]={};
    for(int i=0;i<12;i++) frame[i/4]=(frame[i/4]<<8)|p[i];
    matrix.loadFrame(frame);
    if(matrixReady)Serial2.write(decoder.b,panel::N);
    linked=true;lastFrame=now;
  }
  if(linked && now-lastFrame<800)return;
  linked=false;
  static unsigned previous=~0u;
  unsigned phase=(now/80)%48;
  if(phase==previous)return;
  previous=phase;
  // A single column sweeps left to right twice, followed by a quiet heartbeat.
  uint8_t pixels[8][12]={};
  if(phase<24)for(int y=0;y<8;y++)pixels[y][phase%12]=1;
  else if(phase%12<2)pixels[7][11]=1;
  matrix.renderBitmap(pixels,8,12);
}
