// Keeps the output quiet while nothing is playing. If the output is simply left without data, the
// I2S / DAC hardware repeats its last buffer and you hear a buzz ("brrrr").
void feedSilence() {
  static uint8_t zeros[512];
  if (outReady) volume.write(zeros, sizeof(zeros));   // blocks for ~3 ms: also paces the loop
  else delay(5);
}

// Fills the output's DMA queue with silence. Call it before something slow (opening a new stream takes
// a second or more): the hardware repeats the last buffer when it runs dry, so the last thing it
// holds must be silence, otherwise you hear a buzz ("brrrr") while the new station connects.
void muteOutput() {
  for (int k = 0; k < 40; k++) feedSilence();         // ~20 KB of zeros, more than the DMA queue holds
}
void netTask(void*) {
  static uint8_t buf[512];
  for (;;) {
    if (!netRun) { netIdle = true; vTaskDelay(pdMS_TO_TICKS(10)); continue; }
    netIdle = false;
    int av = icy.available();
    if (av <= 0) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
    size_t n = icy.readBytes(buf, av < (int)sizeof(buf) ? av : (int)sizeof(buf));
    if (n == 0) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
    lastDataMs = millis();
    size_t sent = 0;
    while (sent < n && netRun)                                    // blocks while the ring is full
      sent += xStreamBufferSend(ring, buf + sent, n - sent, pdMS_TO_TICKS(50));
  }
}
// ---------------- metadata callback ----------------
// Runs in the reader task, so it only stores the title; loop() prints and broadcasts it.
void onMeta(MetaDataType type, const char* str, int len) {
  if (type != Title) return;
  int n = min(len, 160);
  memcpy(pendingTitle, str, n);
  pendingTitle[n] = 0;
  titleNew = true;
}

void handleNewTitle() {
  if (!titleNew) return;
  titleNew = false;
  String t(pendingTitle);
  t.trim();
  if (t.length() == 0 || t == nowTitle) return;
  nowTitle = t;
  Serial.println("now playing: " + nowTitle);                     // Serial Monitor
  sendTo(WiFi.broadcastIP(), UDP_TITLE_PORT, nowTitle + "\n");   // UDP, titles only
  uiDirty = true;
}

void stopStream() {
  netRun = false;                                   // tell the reader task to stop and wait until it has
  uint32_t t0 = millis();
  while (!netIdle && millis() - t0 < 1000) delay(2);
  if (streamsOpen) {
    icy.end();                      // the decoder stays allocated
    streamsOpen = false;
  }
  if (ring) xStreamBufferReset(ring);
  playing = false;
  prebuffering = false;
}

bool startStation(int i) {
  if (i < 0 || i >= (int)stations.size()) return false;
    radioOff = false;      // next, prev and play also turn it back on

  muteOutput();                                     // silence first: connecting can take a second or more
  stopStream();
  current = i;
  nowTitle = "";
  deadReported = false;
  uiDirty = true;
  drawUI();
  memFail = false;
  reportStatus();
  Serial.printf("opening station %d: heap=%lu largest block=%lu\n", i + 1,
                (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMaxAllocHeap());
  if (!decReady) {                                                  // the decoder could not start at boot
    memFail = true;
    return false;
  }
  if (!icy.begin(stations[i].url.c_str())) {                        // station problem
    Serial.printf("could not open %s (%s)  heap=%lu largest block=%lu\n", stations[i].url.c_str(),
                  stations[i].url.startsWith("https") ? "https: TLS needs a lot of RAM, in big free blocks" : "http",
                  (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMaxAllocHeap());
    return false;
  }
  streamsOpen = true;
  lastDataMs = millis();
  playing = true;
  prebuffering = true;                                              // fill the ring before the first sound
  prebufStartMs = millis();
  netIdle = false;
  netRun = true;                                                    // start the reader task
  Serial.println("STATION: " + stations[i].name);
  saveLastStation(i);
  return true;
}

// Same name as in the S3 radio: start station i and report it if it can't be started.
void playStation(int i) {
  int n = stations.size();
  if (!n) return;
  i = ((i % n) + n) % n;                         // wraps around both ends
  if (!startStation(i)) reportDead(memFail ? "could not start (out of memory)" : "is not responding");
}

void setVolume(int pct) {
  volPct = constrain(pct, 0, 150);
  volume.setVolume(volPct / 100.0f);
  uiDirty = true;
}

