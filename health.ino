void checkHang() {
  if (millis() - loopAliveMs > 30000) {
    Serial.println("loop hung, restarting");
    ESP.restart();
  }
}


void reportStatus() {
  //if (!reportOn) return;
   if (radioOff || !reportOn) return;

  static unsigned long last = 0;
  if (millis() - last < 5000) return;   // every 5 seconds
  last = millis();

  unsigned ringPct = ring ? xStreamBufferBytesAvailable(ring) * 100 / RING_BYTES : 0;

  Serial.printf("RSSI: %d dBm | heap: %u | min: %u | largest: %u | ring: %u%%\n",
                (int)WiFi.RSSI(),
                (unsigned)ESP.getFreeHeap(),
                (unsigned)ESP.getMinFreeHeap(),
                (unsigned)ESP.getMaxAllocHeap(),
                ringPct);
}

// Broadcasts a dead-station message (once per station start) on the alert port.
void reportDead(const char* reason) {
  if (deadReported) return;
  deadReported = true;
  String name = (current >= 0 && current < (int)stations.size()) ? stations[current].name : String("?");
  String msg = "station " + String(current + 1) + " (" + name + ") " + reason +
               " - remove it with: del " + String(current + 1) + "\n";
  Serial.print(msg);
  sendTo(WiFi.broadcastIP(), UDP_EVENT_PORT, msg);
}


void strike(bool reconnect) {
  if (current != strikeStation || millis() - lastStrikeMs > STRIKE_FORGET_MS) {
    strikes = 0;
    strikeStation = current;
  }
  strikes++;
  Serial.printf("station %d trouble: %d/%d\n", current + 1, strikes, MAX_STRIKES);

  if (strikes >= MAX_STRIKES) {
    deadReported = false;
    reportDead("failed 5 times, skipping");
    strikes = 0;
    startStation((current + 1) % stations.size());
  } else if (reconnect) {
    startStation(current);
  }
  lastStrikeMs = millis();
}

