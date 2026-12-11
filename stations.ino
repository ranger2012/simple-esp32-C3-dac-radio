// ---------------- station file ----------------
// The station that was playing is remembered, so a restart comes back on it.
int loadLastStation() {
  File f = LittleFS.open("/last.txt", "r");
  if (!f) return 0;
  int i = f.readStringUntil('\n').toInt();
  f.close();
  return (i >= 0 && i < (int)stations.size()) ? i : 0;
}
void saveLastStation(int i) {
  static int lastSaved = -1;
  if (i == lastSaved) return;                    // only write the flash when it changes
  File f = LittleFS.open("/last.txt", "w");
  if (!f) return;
  f.println(i);
  f.close();
  lastSaved = i;
}

bool saveStations() {
  File f = LittleFS.open(STATION_FILE, "w");
  if (!f) return false;
  for (auto& s : stations) f.printf("%s,%s\n", s.name.c_str(), s.url.c_str());
  f.close();
  return true;
}

bool stationExists(const String& name, const String& url) {
  for (auto& s : stations)
    if (s.name.equalsIgnoreCase(name) || s.url == url) return true;
  return false;
}

// Adds a station unless the same name or URL is already in the list.
bool addIfNew(const String& name, const String& url) {
  if (stationExists(name, url)) return false;
  stations.push_back({name, url});
  return true;
}

void writeDefaults() {
  stations.clear();
  addIfNew("SomaFM Left Coast 70s",  "http://ice1.somafm.com/seventies-128-mp3");
  addIfNew("SomaFM Underground 80s", "http://ice1.somafm.com/u80s-128-mp3");
  addIfNew("SomaFM The Trip",        "http://ice1.somafm.com/thetrip-128-mp3");
  addIfNew("SomaFM Groove Salad",    "http://ice1.somafm.com/groovesalad-128-mp3");
  addIfNew("Classic FM UK",          "http://media-ice.musicradio.com/ClassicFMMP3");
  addIfNew("Radio Swiss Classic",    "http://stream.srg-ssr.ch/m/rsc_de/mp3_128");
  saveStations();
}

void loadStations() {
  stations.clear();
  File f = LittleFS.open(STATION_FILE, "r");
  if (!f) { writeDefaults(); return; }
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    if (line.length() < 8 || line[0] == '#') continue;
    int sep = line.indexOf(',');                 // "Name,URL" ...
    if (sep < 1) sep = line.indexOf('|');        // ... or "Name|URL"
    if (sep < 1) continue;
    String name = line.substring(0, sep), url = line.substring(sep + 1);
    name.trim(); url.trim();
    if (url.length()) addIfNew(name, url);
  }
  f.close();
  if (stations.empty()) writeDefaults();
}

int findExact(const String& name) {
  for (size_t i = 0; i < stations.size(); i++)
    if (stations[i].name.equalsIgnoreCase(name)) return i;
  return -1;
}
int findLoose(String name) {
  int e = findExact(name);
  if (e >= 0) return e;
  name.toLowerCase();
  for (size_t i = 0; i < stations.size(); i++) {
    String n = stations[i].name; n.toLowerCase();
    if (n.indexOf(name) >= 0) return i;
  }
  return -1;
}

// Exact name, or a name part that matches exactly one station. -1 if none or ambiguous.
int findUnique(String q) {
  q.trim();
  q.toLowerCase();
  if (!q.length()) return -1;
  int found = -1, matches = 0;
  for (int i = 0; i < (int)stations.size(); i++) {
    String n = stations[i].name;
    n.toLowerCase();
    if (n == q) return i;
    if (n.indexOf(q) >= 0) { found = i; matches++; }
  }
  return matches == 1 ? found : -1;
}

bool isNumber(const String& s) {
  if (!s.length()) return false;
  for (size_t i = 0; i < s.length(); i++) if (!isDigit(s[i])) return false;
  return true;
}

