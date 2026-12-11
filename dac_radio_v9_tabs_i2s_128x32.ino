/*
  Internet radio  ->  built-in DAC (WROOM), PDM (WROOM / S3) or an external I2S DAC (WROOM / S3)     no Bluetooth

  Choose the output below (MODE_DAC, MODE_PDM or MODE_I2S).
    MODE_DAC : ESP32 WROOM only. 8-bit DAC, GPIO25 = right, GPIO26 = left.
    MODE_PDM : I2S peripheral in PDM mode on PIN_PDM (default GPIO4). Works on WROOM and S3 (S3 untested).
               Needs a low-pass filter (e.g. 1 kOhm series + 10 nF to ground).
    MODE_I2S : digital I2S to an external DAC / amplifier board (PCM5102A, MAX98357A ...). Best sound.
               WROOM: BCK=26  LRC/WS=25  DIN=27.   S3: BCK=5  LRC/WS=6  DIN=7 (same as the audioI2S radio).
               PCM5102A: tie SCK to GND, power 3.3 V.   MAX98357A: power 5 V, speaker straight on its output.
  DAC and PDM: pin -> 10 uF capacitor -> amplifier / powered speaker input, grounds joined.

  A 32 KB ring buffer of MP3 data (about 2 s) sits between the network and the decoder to stop clicks.
  The song title is announced up to ~2 s before the sound changes, because it arrives with the data.

  Libraries: arduino-audio-tools (pschatzmann), arduino-libhelix, WiFiManager (tzapu), U8g2.
  Board: ESP32 Dev Module (WROOM) or ESP32S3 Dev Module (S3).
  Partition Scheme: Huge APP (3MB No OTA/1MB SPIFFS)  <- gives LittleFS its 1 MB so the station list is kept

  Station file: /stations.csv on the flash (same format as the S3 radio), one per line:
    Name,http://stream-url        ("Name|url" is also accepted when reading)
  Lines starting with # are ignored. If the file is missing, a small built-in list is used.

  UDP commands (port 4210), the same as the S3 radio:
    next | prev            change station
    vol+ | vol-            volume +/- 5 %      (also:  vol <0-150>   100 = original level, above 100 boosts)
    st <n>                 play station number n
    play <name or n>       play by name (case-insensitive, partial match is fine) or by number
    list                   next 10 stations after the current one (* marks the playing one)
    list <n>               10 stations starting at number n (wraps around the end)
    add <name>|<url>       add a station (saved to the file, no flashing needed); a comma instead of | also works
    del <n or name>        delete by number, or by an exact / unique name (saved to the file)
    info                   reply with the current station and track
    (extras: status = output mode, volume, free RAM;  reload = re-read the station file;
     reboot = restart the ESP, which comes back on the same station and clears a fragmented heap)

  List pages: every "list" reply is sent one line per packet, to whoever asked and
  also broadcast on UDP port 4213 (listen with:  nc -u -l 4213).
  Song titles: the title text alone is broadcast on UDP port 4211.
  Dead stations: a message such as
    station 7 (Lush) is not responding - remove it with: del 7
  is broadcast on UDP port 4212.

*/

#include <WiFiManager.h>
#include <WiFiUdp.h>
#include <LittleFS.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <vector>

// ---------------- choose the output ----------------
//#define MODE_DAC      // WROOM only
//#define MODE_PDM
#define MODE_I2S

#if defined(MODE_DAC) && !defined(CONFIG_IDF_TARGET_ESP32)
  #error "MODE_DAC needs the original ESP32 (WROOM). The S3 has no DAC: use MODE_PDM."
#endif
#if !defined(MODE_DAC) && !defined(MODE_PDM) && !defined(MODE_I2S)
  #error "Define MODE_DAC, MODE_PDM or MODE_I2S."
#endif

#include "AudioTools.h"
#include "AudioTools/AudioCodecs/CodecMP3Helix.h"
#include "AudioTools/Communication/AudioHttp.h"   // URLStream / ICYStream live here
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#if defined(MODE_DAC)
  #if __has_include("AudioTools/AudioLibs/AnalogAudio.h")
    #include "AudioTools/AudioLibs/AnalogAudio.h"
  #elif __has_include("AudioLibs/AnalogAudio.h")
    #include "AudioLibs/AnalogAudio.h"
  #endif
#endif

#include <Ticker.h>

Ticker watchdog;
volatile uint32_t loopAliveMs = 0;



// ---------------- settings ----------------
const int      PIN_PDM            = 4;             // PDM data pin (MODE_PDM)
#if defined(CONFIG_IDF_TARGET_ESP32)
  const int    I2S_BCK_GPIO        = 26;            // MODE_I2S, WROOM
  const int    I2S_WS_GPIO         = 25;
  const int    I2S_DATA_GPIO       = 27;
#else
  const int    I2S_BCK_GPIO        = 5;             // MODE_I2S, S3 (same pins as the audioI2S radio)
  const int    I2S_WS_GPIO         = 6;
  const int    I2S_DATA_GPIO       = 7;
#endif
#if defined(CONFIG_IDF_TARGET_ESP32)
  const int    PIN_SDA            = 21;            // OLED I2C, WROOM
  const int    PIN_SCL            = 22;
#else
  const int    PIN_SDA            = 8;             // OLED I2C, S3 (adjust to your wiring)
  const int    PIN_SCL            = 9;
#endif
#define REBOOT_AFTER_DELETING_CURRENT 1   // 1 = deleting the playing station moves to the next one and restarts the ESP (clean memory);
                                                  // 0 = it tries to open the next station straight away
const char*    STATION_FILE       = "/stations.csv";
const uint16_t UDP_CMD_PORT       = 4210;
const uint16_t UDP_TITLE_PORT     = 4211;
const uint16_t UDP_EVENT_PORT     = 4211;
const uint16_t UDP_LIST_PORT      = 4211;
const int      LIST_PAGE_SIZE     = 10;            // stations per "list" reply
const uint32_t NO_DATA_TIMEOUT_MS = 10000;         // no audio for this long = station reported as not responding

// ---------------- globals ----------------
struct Station { String name; String url; };
std::vector<Station> stations;
int  current = -1;
bool playing = false;
int  volPct = 12;
bool deadReported = false;      // dead-station message is sent once per station start
IPAddress replyIp;              // who sent the command being handled
uint16_t  replyPort = 0;
volatile uint32_t lastDataMs = 0;

String nowTitle = "";
bool   uiDirty = true;

// ---- audio path: HTTP/ICY -> MP3 decoder -> volume -> DAC / PDM output ----
#if defined(MODE_DAC)
  AnalogAudioStream out;                       // GPIO25 = right, GPIO26 = left
  const char* OUTPUT_NAME = "DAC 25/26";
#elif defined(MODE_PDM)
  I2SStream out;                               // I2S peripheral in PDM mode
  const char* OUTPUT_NAME = "PDM";
#else
  I2SStream out;                               // I2S to an external DAC / amplifier
  const char* OUTPUT_NAME = "I2S";
#endif
VolumeStream                 volume(out);
ICYStream                    icy;              // HTTP stream + ICY metadata
audio_tools::MP3DecoderHelix mp3;              // qualified: plain MP3DecoderHelix picks the raw libhelix class
EncodedAudioStream           dec(&volume, &mp3);

// ---- network ring buffer ----
// A reader task fills it with MP3 bytes from the stream; the main loop decodes from it.
// It absorbs Wi-Fi and server hiccups, so the output keeps playing smoothly (no clicks).
const size_t RING_BYTES    = 32 * 1024;   // ~2 s of a 128 kbps stream
const size_t PREFILL_BYTES = 8 * 1024;   // fill this much before (re)starting playback (~0.75 s)
StreamBufferHandle_t ring = nullptr;
volatile bool netRun  = false;            // the reader task may read from the stream
volatile bool netIdle = true;             // the reader task confirms it is idle
bool     outReady = false;                // output + volume stage started
bool     decReady = false;                // decoder allocated once at boot and kept (no re-allocation per station)
bool     prebuffering = false;
uint32_t prebufStartMs = 0;
char     pendingTitle[161];
volatile bool titleNew = false;

bool radioOff = false;
bool reportOn = true;


WiFiUDP udpIn, udpOut;
// U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);
U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);
// ---------------- playback ----------------
bool streamsOpen = false;     // true only while icy + decoder are really started (ending an un-started stream can assert)
bool memFail = false;         // set when the decoder could not get RAM; this is not the station's fault

const int      MAX_STRIKES      = 5;
const uint32_t STRIKE_FORGET_MS = 120000;
int      strikes = 0;
int      strikeStation = -1;
uint32_t lastStrikeMs = 0;
// ---------------- setup / loop ----------------
void setup() {
  Serial.begin(115200);
  AudioToolsLogger.begin(Serial, AudioToolsLogLevel::Error);   // Serial printing is slow and can itself cause gaps in the audio

  LittleFS.begin(true);
  Wire.begin(PIN_SDA, PIN_SCL);
  u8g2.begin();
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.clearBuffer();
  u8g2.drawStr(0, 10, "Connecting WiFi...");
  u8g2.sendBuffer();

  WiFiManager wm;
  wm.autoConnect("DAC-Radio");       // config portal if no saved WiFi
  WiFi.setSleep(false);              // Wi-Fi power-saving delays incoming data and makes the audio click
  Serial.printf("heap after WiFi: %lu (largest block %lu)\n", (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMaxAllocHeap());

  loadStations();
  udpIn.begin(UDP_CMD_PORT);
  icy.setMetadataCallback(onMeta);

  // output: starts at 44.1 kHz stereo; the decoder re-sets it when a stream has another rate
  AudioInfo info(44100, 2, 16);
#if defined(MODE_DAC)
  auto ocfg = out.defaultConfig(TX_MODE);
  ocfg.copyFrom(info);
  if (!out.begin(ocfg)) Serial.println("DAC output failed to start");
#elif defined(MODE_PDM)
  auto ocfg = out.defaultConfig(TX_MODE);
  ocfg.copyFrom(info);
  ocfg.signal_type = PDM;
  ocfg.pin_data = PIN_PDM;
  if (!out.begin(ocfg)) Serial.println("PDM output failed to start");
#else
  auto ocfg = out.defaultConfig(TX_MODE);
  ocfg.copyFrom(info);
  ocfg.pin_bck  = I2S_BCK_GPIO;
  ocfg.pin_ws   = I2S_WS_GPIO;
  ocfg.pin_data = I2S_DATA_GPIO;
  if (!out.begin(ocfg)) Serial.println("I2S output failed to start");
#endif
  auto vcfg = volume.defaultConfig();
  vcfg.copyFrom(info);
  vcfg.allow_boost = true;           // lets the volume go above 100% (up to 150% here)
  volume.begin(vcfg);
  volume.setVolume(volPct / 100.0f);
  outReady = true;
  decReady = dec.begin();            // allocate the MP3 decoder ONCE, while RAM is still in big free blocks
  if (!decReady) Serial.println("decoder failed to start");

  Serial.println("Ready. IP: " + WiFi.localIP().toString());
  ring = xStreamBufferCreate(RING_BYTES, 1);
  if (!ring) Serial.println("not enough RAM for the ring buffer");
  xTaskCreatePinnedToCore(netTask, "net", 4096, nullptr, 2, nullptr, 0);   // reader task on core 0
  playStation(loadLastStation());
  drawUI();

    loopAliveMs = millis();
  watchdog.attach(5, checkHang);

}

void loop() {
  loopAliveMs = millis();

  pollUdp();
  handleNewTitle();
  reportStatus();

  if (playing) {
    if (prebuffering) {
      if (xStreamBufferBytesAvailable(ring) >= PREFILL_BYTES || millis() - prebufStartMs > 6000) {
        prebuffering = false;
      } else {
        feedSilence();
      }
    }

    if (!prebuffering) {
      static uint32_t emptySince = 0;
      uint8_t buf[512];
      size_t n = xStreamBufferReceive(ring, buf, sizeof(buf), 0);

      if (n > 0) {
        emptySince = 0;
        dec.write(buf, n);                 // blocks at the speed of the output
      } else {
        if (!emptySince) {
          emptySince = millis();           // buffer just ran empty: start timing
        } else if (millis() - emptySince > 300) {
          prebuffering = true;             // empty for 300 ms: refill
          prebufStartMs = millis();
          emptySince = 0;
          strike(false);
        }
        feedSilence();                     // only when there's no data
      }
    }

    if (millis() - lastDataMs > NO_DATA_TIMEOUT_MS) strike(true);   // reconnect
  } else {
    feedSilence();
        if (!radioOff && current >= 0 && millis() - lastStrikeMs > 3000) strike(true);
 //   if (current >= 0 && millis() - lastStrikeMs > 3000) strike(true);   // open failed: retry
  }

  if (uiDirty) drawUI();
   
  //scrollTitle();

}
 