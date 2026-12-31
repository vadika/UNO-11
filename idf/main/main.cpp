void boardStart();
void boardLoop();

extern "C" void app_main(){
  boardStart();
  for(;;)boardLoop();
}
