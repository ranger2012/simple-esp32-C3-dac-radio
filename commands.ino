
// ---------------- UDP helpers ----------------
void sendTo(IPAddress ip, uint16_t port, const String& msg) {
  udpOut.beginPacket(ip, port);
  udpOut.print(msg);
  udpOut.endPacket();
}
void sendEvent(const String& msg) {
  Serial.println(msg);
  sendTo(WiFi.broadcastIP(), UDP_EVENT_PORT, msg);
}

// ---------------- replies and list pages ----------------
void reply(const String& text) { sendTo(replyIp, replyPort, text); }

// One list line goes out as its own UDP packet: back to the asker and on the list channel.
void sendListLine(const String& line) {
  reply(line);
  sendTo(WiFi.broadcastIP(), UDP_LIST_PORT, line);
  delay(2);                                      // lets the network stack send the packet
}

// Sends `count` stations starting at index `start`, wrapping around the end of the list,
// one line per packet. The numbers are 1-based and work with "st <n>" and "play <n>".
void sendList(int start, int count) {
  int n = stations.size();
  if (!n) { sendListLine("LIST: empty\n"); return; }
  count = min(count, n);
  sendListLine("LIST " + String(count) + " of " + String(n) + "\n");
  for (int k = 0; k < count; k++) {
    int i = (start + k) % n;
    sendListLine(String(i + 1) + ": " + stations[i].name.substring(0, 60) +
                 (i == current ? " *" : "") + "\n");
  }
}

// ---------------- UDP commands ----------------
void handleCommand(String raw, IPAddress ip, uint16_t port) {
  replyIp = ip;
  replyPort = port;
  raw.trim();
  if (!raw.length()) return;
  String cmd = raw;
  cmd.toLowerCase();
  Serial.printf("UDP command: %s\n", raw.c_str());

  if (cmd == "next") {
    playStation(current + 1);
  } else if (cmd == "prev") {
    playStation(current - 1);
  } else if (cmd == "vol+") {
    setVolume(volPct + 5);
  } else if (cmd == "vol-") {
    setVolume(volPct - 5);
  } else if (cmd.startsWith("vol ")) {
    setVolume(raw.substring(4).toInt());
  } else if (cmd.startsWith("st ")) {
    int num = cmd.substring(3).toInt();
    if (num >= 1 && num <= (int)stations.size()) playStation(num - 1);
    else { reply("no station " + String(num) + "\n"); return; }
  } else if (cmd.startsWith("play ")) {
    String query = raw.substring(5);
    query.trim();
    int idx = isNumber(query) ? query.toInt() - 1 : findLoose(query);
    if (idx < 0 || idx >= (int)stations.size()) { reply("not found: " + query + "\n"); return; }
    playStation(idx);
  } else if (cmd == "list" || cmd.startsWith("list ")) {
    int n = stations.size();
    String arg = (raw.length() > 5) ? raw.substring(5) : "";
    arg.trim();
    int start, count = LIST_PAGE_SIZE;
    if (isNumber(arg)) {
      start = constrain(arg.toInt(), 1, max(n, 1)) - 1;        // "list 101" -> 101..110
    } else {
      start = (current + 1) % max(n, 1);                       // the ones after the playing station
      count = min(count, n - 1);                               // never repeat the playing one
    }
    sendList(start, count);                                    // one line per packet, to the asker and on port 4213
    return;
  } else if (cmd.startsWith("add ")) {
    String rest = raw.substring(4);
    int sep = rest.indexOf('|');                 // "Name|URL" (preferred) ...
    if (sep < 0) sep = rest.indexOf(',');        // ... or "Name,URL"
    String name = sep > 0 ? rest.substring(0, sep) : String("");
    String url  = sep > 0 ? rest.substring(sep + 1) : String("");
    name.trim();
    url.trim();
    if (!name.length() || !url.startsWith("http")) {
      reply("usage: add <name>|<http url>   (a comma works too)\n");
      return;
    }
    if (stationExists(name, url)) {
      reply("already in the list: " + name + "\n");
      return;
    }
    stations.push_back({name, url});
    bool saved = saveStations();
    reply("added " + String(stations.size()) + " " + name + (saved ? "\n" : " (not saved to file)\n"));
    return;
  } else if (cmd.startsWith("del ")) {
    String arg = raw.substring(4);
    arg.trim();
    int idx = isNumber(arg) ? arg.toInt() - 1 : findUnique(arg);
    if (stations.size() <= 1 || idx < 0 || idx >= (int)stations.size()) {
      reply("cannot delete \"" + arg + "\" (use its number, or a name that matches exactly one station)\n");
      return;
    }
    uint32_t heapBefore = ESP.getFreeHeap();
    String removed = stations[idx].name;
    stations.erase(stations.begin() + idx);
    saveStations();
    String memInfo = "  (heap " + String((unsigned long)heapBefore) + " -> " + String((unsigned long)ESP.getFreeHeap()) +
                     ", largest block " + String((unsigned long)ESP.getMaxAllocHeap()) + ")";
    if (idx == current) {
      // The playing station is gone: the next one in line (it slid into this slot) becomes the current one,
      // and it is saved, so even a restart comes back on it.
      int next = (idx < (int)stations.size()) ? idx : 0;
      current = next;
      saveLastStation(next);
      uiDirty = true;
#if REBOOT_AFTER_DELETING_CURRENT
      reply("deleted " + removed + ", restarting to play the next station: " + stations[next].name + "\n");
      delay(300);                                  // let the reply go out
      ESP.restart();
#else
      reply("deleted " + removed + memInfo + "\n");
      playStation(next);
#endif
      return;
    }
    if (idx < current) {                           // numbers below the playing station shifted down by one
      current--;
      saveLastStation(current);                    // keep the saved number pointing at the same station
      uiDirty = true;
    }
    reply("deleted " + removed + memInfo + "\n");
    return;
      } else if (cmd == "off") {
    radioOff = true;
    muteOutput();
    stopStream();
    nowTitle = "";
    uiDirty = true;
    reply("radio off\n");
    return;
  } else if (cmd == "on") {
    if (!playing) playStation(current);
  } else if (cmd == "report off" || cmd == "report on") {
    reportOn = (cmd == "report on");
    reply(cmd + "\n");
    return;
    } else if (cmd == "status") {
    reply("out=" + String(OUTPUT_NAME) + " playing=" + String(playing) +
          " vol=" + String(volPct) +
          " rssi=" + String((int)WiFi.RSSI()) +
          " heap=" + String((unsigned long)ESP.getFreeHeap()) +
          " minheap=" + String((unsigned long)ESP.getMinFreeHeap()) +
          " maxblock=" + String((unsigned long)ESP.getMaxAllocHeap()) +
          " ring=" + String((unsigned long)(ring ? xStreamBufferBytesAvailable(ring) * 100 / RING_BYTES : 0)) + "%\n");
    return;
  } else if (cmd == "reboot") {
    reply("rebooting, back in a few seconds\n");
    delay(300);                                  // let the reply go out
    ESP.restart();
  } else if (cmd == "reload") {
    loadStations();
    reply("reloaded " + String(stations.size()) + " stations\n");
    return;
  } else if (cmd != "info") {
    reply("unknown command. try: next prev vol+ vol- vol <n> st <n> play <name|n> list [n] add del info\n");
    return;
  }

  String name = (current >= 0 && current < (int)stations.size()) ? stations[current].name : String("-");
  reply("station " + String(current + 1) + " | vol " + String(volPct) + " | " + name + " | " + nowTitle + "\n");
}

void pollUdp() {
  int len = udpIn.parsePacket();
  if (len <= 0) return;
  char buf[256];
  int n = udpIn.read(buf, sizeof(buf) - 1);
  if (n <= 0) return;
  buf[n] = 0;
  IPAddress ip = udpIn.remoteIP();
  uint16_t port = udpIn.remotePort();
  handleCommand(String(buf), ip, port);
}

