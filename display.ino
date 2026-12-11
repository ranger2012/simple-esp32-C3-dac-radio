// ---------------- OLED ----------------
void drawUIold() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tf);
  String st = (current >= 0 && current < (int)stations.size()) ? stations[current].name : "-";
  u8g2.drawUTF8(0, 9, st.substring(0, 21).c_str());
  u8g2.drawUTF8(0, 21, (String(OUTPUT_NAME) + "  vol " + String(volPct)).c_str());
  u8g2.drawHLine(0, 24, 128);
  // title wrapped over 3 lines of 21 chars
  for (int l = 0; l < 3; l++) {
    int start = l * 21;
    if ((int)nowTitle.length() <= start) break;
    u8g2.drawUTF8(0, 37 + l * 12, nowTitle.substring(start, start + 21).c_str());
  }
  u8g2.sendBuffer();
  uiDirty = false;
}

//  non scrolling =============

void drawUI() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tf);

  // line 1: station name, volume on the right
  String st = (current >= 0 && current < (int)stations.size()) ? stations[current].name : "-";
  u8g2.drawUTF8(0, 8, st.substring(0, 17).c_str());
  String v = String(volPct);
  u8g2.drawStr(128 - u8g2.getStrWidth(v.c_str()), 8, v.c_str());

  u8g2.drawHLine(0, 10, 128);

  // lines 2 and 3: song title
  for (int l = 0; l < 2; l++) {
    int start = l * 21;
    if ((int)nowTitle.length() <= start) break;
    u8g2.drawUTF8(0, 21 + l * 10, nowTitle.substring(start, start + 21).c_str());
  }

  u8g2.sendBuffer();
  uiDirty = false;
}

/* end of non scrolling*/


/* scrolling display below*/
/*
int scrollX = 0;
const int SCROLL_GAP = 30;        // space before the title repeats

void drawTitle() {
  u8g2.setDrawColor(0);
  u8g2.drawBox(0, 16, 128, 16);   // clear the bottom half
  u8g2.setDrawColor(1);
  u8g2.setFont(u8g2_font_7x13_tf);

  int w = u8g2.getUTF8Width(nowTitle.c_str());
  u8g2.drawUTF8(-scrollX, 28, nowTitle.c_str());
  if (w > 128) u8g2.drawUTF8(w + SCROLL_GAP - scrollX, 28, nowTitle.c_str());
}

void drawUI() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tf);

  String st = (current >= 0 && current < (int)stations.size()) ? stations[current].name : "-";
  u8g2.drawUTF8(0, 8, st.substring(0, 17).c_str());
  String v = String(volPct);
  u8g2.drawStr(128 - u8g2.getStrWidth(v.c_str()), 8, v.c_str());
  u8g2.drawHLine(0, 11, 128);

  scrollX = 0;
  drawTitle();
  u8g2.sendBuffer();
  uiDirty = false;
}

void scrollTitle() {
  static uint32_t last = 0;
  if (radioOff || millis() - last < 60) return;
  last = millis();

  u8g2.setFont(u8g2_font_7x13_tf);
  int w = u8g2.getUTF8Width(nowTitle.c_str());
  if (w <= 128) return;           // short titles stay still

  scrollX = (scrollX + 2) % (w + SCROLL_GAP);
  drawTitle();
  u8g2.updateDisplayArea(0, 2, 16, 2);   // send only the bottom half
}

end of scrolling */