// Wi-Fi voting on the M5Stack CoreS3 / CoreS3 SE: phones become voting controllers.
//
// The CoreS3 runs its own open Wi-Fi network, "CoreS3 vote". It answers every name lookup
// with its own address, so when a phone joins, the phone's "sign in to network" page pops up
// with the CoreS3's voting page in it (a captive portal, as hotel Wi-Fi uses). There is no
// internet: everything stays between the phones and the CoreS3. Each phone has one vote,
// which it can change; the CoreS3's screen shows the results live, and so does every phone.
//
// The polls: Next poll steps through the ones in include/polls.h (edit them before flashing).
// For a one-off poll, whoever runs it opens 192.168.4.1/admin on their phone and enters the
// code shown on the CoreS3's screen (new each start), a question and 2 to 4 answers. Whichever
// poll is showing is kept across restarts.
//
// Buttons: Next poll, Reset votes. Serial: "shot" saves the screen (tools/screenshot.py); "log" prints
// each vote.
#include <M5Unified.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <Preferences.h>
#include "polls.h"

static const char *NETWORK = "CoreS3 vote";
static const int MAX_PHONES = 15;           // the most the ESP32-S3's access point allows
enum { MAX_ANSWERS = 4, MAX_QUESTION = 80, MAX_ANSWER = 40 };

// ---- the poll and the votes --------------------------------------------------------------
static const int N_DEFAULTS = sizeof DEFAULT_POLLS / sizeof DEFAULT_POLLS[0];
static String question;
static String answers[MAX_ANSWERS];
static int nAnswers;
static int defaultIndex;                    // which default poll is showing (-1: a one-off)
static uint32_t pollId;                     // changes with each new poll, so pages redraw
static char code[5];                        // for setting the poll; new each start
static Preferences prefs;

// One vote per phone, kept by its address on this network.
struct Vote { uint32_t ip; int8_t choice; };
static Vote votes[32];
static int nVotes;
static bool changed = true, logging;

static void tally(int count[MAX_ANSWERS]) {
  for (int i = 0; i < MAX_ANSWERS; i++) count[i] = 0;
  for (int i = 0; i < nVotes; i++) if (votes[i].choice >= 0 && votes[i].choice < nAnswers) count[votes[i].choice]++;
}

static void castVote(uint32_t ip, int choice) {
  for (int i = 0; i < nVotes; i++)
    if (votes[i].ip == ip) { votes[i].choice = choice; changed = true; return; }
  if (nVotes < 32) { votes[nVotes++] = {ip, (int8_t)choice}; changed = true; }
}

static void useDefault(int i) {
  defaultIndex = i;
  const DefaultPoll &d = DEFAULT_POLLS[i];
  question = d.question;
  nAnswers = 0;
  for (int k = 0; k < MAX_ANSWERS && d.answers[k]; k++) answers[nAnswers++] = d.answers[k];
}

static void savePoll() {                    // whichever poll is showing
  prefs.begin("vote", false);
  prefs.putChar("d", defaultIndex);
  prefs.putString("q", question);
  prefs.putUChar("n", nAnswers);
  for (int i = 0; i < nAnswers; i++) prefs.putString(("a" + String(i)).c_str(), answers[i]);
  prefs.end();
}

static void loadPoll() {
  prefs.begin("vote", true);
  int d = prefs.getChar("d", 0);
  if (d < 0 && prefs.isKey("q")) {          // a one-off poll from the admin page
    defaultIndex = -1;
    question = prefs.getString("q");
    nAnswers = constrain(prefs.getUChar("n", 2), 2, MAX_ANSWERS);
    for (int i = 0; i < nAnswers; i++) answers[i] = prefs.getString(("a" + String(i)).c_str());
  } else useDefault(d >= 0 && d < N_DEFAULTS ? d : 0);
  prefs.end();
}

static void newPoll() {                     // after any change of poll
  savePoll();
  nVotes = 0;                               // a new poll starts from nothing
  pollId++;
  changed = true;
}

// ---- the web side --------------------------------------------------------------------------
static DNSServer dns;
static WebServer web(80);

// The voting page: the question, a big button per answer, and the results, refreshed every
// 2 s. Text from the poll goes in with textContent, never as HTML.
static const char PAGE[] PROGMEM = R"HTML(<!doctype html><html><head>
<meta name="viewport" content="width=device-width,initial-scale=1"><title>CoreS3 vote</title>
<style>
body{font-family:system-ui,sans-serif;margin:0;padding:20px;background:#0b1020;color:#eee}
h1{font-size:1.4em;margin:0 0 16px}button{display:block;width:100%;margin:10px 0;padding:18px;
font-size:1.2em;border:0;border-radius:12px;color:#fff}button.mine{outline:3px solid #fff}
.c0{background:#1f8a70}.c1{background:#3b6fd8}.c2{background:#b8425a}.c3{background:#c9842a}
.bar{height:14px;border-radius:7px;margin:4px 0 12px}.l{font-size:.9em}p{color:#99a}</style></head><body>
<h1 id="q"></h1><div id="b"></div><div id="r"></div>
<p>Votes are counted on the CoreS3 in front of you. No internet: this page comes from it.</p>
<script>
function el(t,c,x){var e=document.createElement(t);if(c)e.className=c;if(x!=null)e.textContent=x;return e}
function draw(d){document.getElementById('q').textContent=d.q;var b=document.getElementById('b'),r=document.getElementById('r');
b.innerHTML='';r.innerHTML='';var t=d.n.reduce(function(s,x){return s+x},0);
d.a.forEach(function(a,i){var k=el('button','c'+i+(i==d.mine?' mine':''),a);k.onclick=function(){get('/vote?c='+i)};b.appendChild(k);
r.appendChild(el('div','l',a+': '+d.n[i]));var p=t?Math.round(100*d.n[i]/t):0;var bar=el('div','bar c'+i);bar.style.width=Math.max(p,2)+'%';r.appendChild(bar);});}
function get(u){fetch(u).then(function(x){return x.json()}).then(draw).catch(function(){})}
get('/results');setInterval(function(){get('/results')},2000);
</script></body></html>)HTML";

// Setting the poll: the code from the CoreS3's screen, a question and 2 to 4 answers.
static const char ADMIN[] PROGMEM = R"HTML(<!doctype html><html><head>
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Set the poll</title>
<style>body{font-family:system-ui,sans-serif;margin:0;padding:20px;background:#0b1020;color:#eee}
input{display:block;width:100%;box-sizing:border-box;margin:6px 0 14px;padding:12px;font-size:1.1em;border-radius:8px;border:0}
button{width:100%;padding:16px;font-size:1.2em;border:0;border-radius:12px;background:#1f8a70;color:#fff}
#m{margin-top:14px}</style></head><body>
<h1>Set the poll</h1>
<label>Code on the CoreS3's screen<input id="code" inputmode="numeric" maxlength="4"></label>
<label>Question<input id="q" maxlength="80"></label>
<label>Answers (2 to 4)<input id="a0" maxlength="40"><input id="a1" maxlength="40">
<input id="a2" maxlength="40" placeholder="optional"><input id="a3" maxlength="40" placeholder="optional"></label>
<button onclick="go()">Start this poll</button><div id="m"></div>
<script>
function go(){var p=new URLSearchParams();['code','q','a0','a1','a2','a3'].forEach(function(k){p.append(k,document.getElementById(k).value)});
fetch('/admin/set',{method:'POST',body:p}).then(function(r){return r.text()}).then(function(t){document.getElementById('m').textContent=t})}
</script></body></html>)HTML";

static String jsonString(const String &s) {   // quoted, with quotes, backslashes and controls escaped
  String out = "\"";
  for (unsigned i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') { out += '\\'; out += c; }
    else if ((uint8_t)c < 0x20) { char e[8]; snprintf(e, sizeof e, "\\u%04x", c); out += e; }
    else out += c;
  }
  return out + "\"";
}

static void sendResults() {
  int count[MAX_ANSWERS];
  tally(count);
  uint32_t ip = (uint32_t)web.client().remoteIP();
  int mine = -1;
  for (int i = 0; i < nVotes; i++) if (votes[i].ip == ip) mine = votes[i].choice;
  String json = "{\"id\":" + String(pollId) + ",\"q\":" + jsonString(question) + ",\"a\":[";
  for (int i = 0; i < nAnswers; i++) json += (i ? "," : "") + jsonString(answers[i]);
  json += "],\"n\":[";
  for (int i = 0; i < nAnswers; i++) json += (i ? "," : "") + String(count[i]);
  json += "],\"mine\":" + String(mine) + "}";
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "application/json", json);
}

static void setPoll() {
  if (web.arg("code") != code) { web.send(403, "text/plain", "Wrong code: use the one on the CoreS3's screen."); return; }
  String q = web.arg("q"), a[MAX_ANSWERS];
  q.trim();
  int n = 0;
  for (int i = 0; i < MAX_ANSWERS; i++) {
    String x = web.arg("a" + String(i));
    x.trim();
    if (x.length()) a[n++] = x.substring(0, MAX_ANSWER);
  }
  if (!q.length() || n < 2) { web.send(400, "text/plain", "Needs a question and at least 2 answers."); return; }
  question = q.substring(0, MAX_QUESTION);
  nAnswers = n;
  for (int i = 0; i < n; i++) answers[i] = a[i];
  defaultIndex = -1;
  newPoll();
  web.send(200, "text/plain", "Poll started. Voters' pages update within 2 seconds.");
}

static void redirectToPage() {
  web.sendHeader("Location", "http://192.168.4.1/", true);
  web.send(302, "text/plain", "");
}

static void startWeb() {
  web.on("/", [] { web.send_P(200, "text/html", PAGE); });
  web.on("/results", sendResults);
  web.on("/vote", [] {
    int c = web.arg("c").toInt();
    if (c >= 0 && c < nAnswers) {
      castVote((uint32_t)web.client().remoteIP(), c);
      if (logging) Serial.printf("vote %d from %s\n", c + 1, web.client().remoteIP().toString().c_str());
    }
    sendResults();
  });
  web.on("/admin", HTTP_GET, [] { web.send_P(200, "text/html", ADMIN); });
  web.on("/admin/set", HTTP_POST, setPoll);
  // Phones check for internet on these addresses; sending them to the page instead is what
  // makes the "sign in to network" page pop up with it.
  for (const char *path : {"/generate_204", "/gen_204", "/hotspot-detect.html", "/library/test/success.html",
                           "/connecttest.txt", "/ncsi.txt", "/success.txt", "/canonical.html"})
    web.on(path, redirectToPage);
  web.onNotFound(redirectToPage);
  web.begin();
}

// ---- screen ------------------------------------------------------------------------------
static int W, H;
static const int BTN_Y = 272, BTN_H = 42;
static const uint16_t COLOUR[MAX_ANSWERS] = {0x1C4E, 0x3B7B, 0xB20B, 0xCC25};   // as on the page
static M5Canvas canvas(&M5.Display);

static void drawButton(int x, int w, const char *label, uint16_t bg) {
  M5.Display.fillRoundRect(x, BTN_Y, w, BTN_H, 8, bg);
  M5.Display.setTextColor(TFT_WHITE, bg);
  M5.Display.setTextDatum(middle_center);
  M5.Display.setFont(&fonts::FreeSansBold9pt7b);
  M5.Display.drawString(label, x + w / 2, BTN_Y + BTN_H / 2);
}

// Text cut to fit a width, with "..." if it was cut.
static String fit(const String &s, int width) {
  if (canvas.textWidth(s) <= width) return s;
  String t = s;
  while (t.length() > 1 && canvas.textWidth(t + "...") > width) t.remove(t.length() - 1);
  return t + "...";
}

// The question over up to two lines, broken between words.
static int drawQuestion(int y) {
  canvas.setFont(&fonts::FreeSansBold9pt7b);
  canvas.setTextColor(TFT_WHITE);
  canvas.setTextDatum(top_left);
  int width = W - 16;
  if (canvas.textWidth(question) <= width) { canvas.drawString(question, 8, y); return y + 24; }
  int cut = question.length();
  while (cut > 0 && (question[cut - 1] != ' ' || canvas.textWidth(question.substring(0, cut - 1)) > width)) cut--;
  if (cut == 0) cut = question.length() / 2;
  canvas.drawString(question.substring(0, cut), 8, y);
  canvas.drawString(fit(question.substring(cut), width), 8, y + 20);
  return y + 44;
}

// Everything above the button: how to join, the question and a bar per answer. Drawn
// off-screen and copied over in one go, so nothing flickers.
static void drawResults() {
  int count[MAX_ANSWERS];
  tally(count);
  int total = 0;
  for (int i = 0; i < nAnswers; i++) total += count[i];
  canvas.fillSprite(TFT_BLACK);
  canvas.fillRect(0, 0, W, 50, TFT_NAVY);
  canvas.setTextColor(TFT_WHITE);
  canvas.setTextDatum(top_center);
  canvas.setFont(&fonts::Font2);
  canvas.drawString("Vote from your phone: join Wi-Fi", W / 2, 6);
  canvas.setFont(&fonts::FreeSansBold9pt7b);
  canvas.drawString(NETWORK, W / 2, 26);
  int y = drawQuestion(58);
  int rowH = (216 - y) / nAnswers;
  char s[48];
  for (int i = 0; i < nAnswers; i++) {
    int ry = y + i * rowH;
    canvas.setFont(&fonts::Font2);
    canvas.setTextColor(TFT_LIGHTGREY);
    canvas.setTextDatum(top_right);
    snprintf(s, sizeof s, "%d", count[i]);
    canvas.drawString(s, W - 8, ry);
    canvas.setTextDatum(top_left);
    canvas.drawString(fit(answers[i], W - 50), 8, ry);
    int full = W - 16, w = total ? full * count[i] / total : 0;
    int bh = min(16, rowH - 22);
    canvas.fillRoundRect(8, ry + 18, full, bh, 6, 0x2104);
    if (w) canvas.fillRoundRect(8, ry + 18, max(w, 12), bh, 6, COLOUR[i]);
  }
  canvas.setFont(&fonts::Font2);
  canvas.setTextColor(TFT_DARKGREY);
  canvas.setTextDatum(top_center);
  snprintf(s, sizeof s, "%d vote%s, %d phone%s connected", total, total == 1 ? "" : "s",
           WiFi.softAPgetStationNum(), WiFi.softAPgetStationNum() == 1 ? "" : "s");
  canvas.drawString(s, W / 2, 218);
  canvas.drawString("Admin page: 192.168.4.1/admin", W / 2, 234);
  snprintf(s, sizeof s, "Admin code: %s", code);
  canvas.setTextColor(TFT_LIGHTGREY);
  canvas.drawString(s, W / 2, 250);
  canvas.pushSprite(0, 0);
}

static void screenshot() {
  static uint16_t row[320];
  Serial.printf("SHOT %d %d\n", W, H);
  for (int y = 0; y < H; y++) {
    M5.Display.readRect(0, y, W, 1, row);
    Serial.write((const uint8_t *)row, W * 2);
  }
  Serial.flush();
}

// ---- main ----------------------------------------------------------------------------------
void setup() {
  M5.begin();
  Serial.begin(115200);
  M5.Display.setRotation(1);                // portrait on the CoreS3, as the other demos
  W = M5.Display.width();
  H = M5.Display.height();
  M5.Display.fillScreen(TFT_BLACK);
  canvas.setPsram(true);
  canvas.createSprite(W, BTN_Y - 4);
  snprintf(code, sizeof code, "%04u", (unsigned)(esp_random() % 10000));
  loadPoll();
  WiFi.mode(WIFI_AP);
  WiFi.softAP(NETWORK, NULL, 1, 0, MAX_PHONES);   // open: no password to type
  WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t) { changed = true; },
               ARDUINO_EVENT_WIFI_AP_STACONNECTED);
  WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t) { changed = true; },
               ARDUINO_EVENT_WIFI_AP_STADISCONNECTED);
  dns.start(53, "*", WiFi.softAPIP());      // every name points here
  startWeb();
  drawButton(6, W / 2 - 9, "Next poll", TFT_DARKCYAN);
  drawButton(W / 2 + 3, W / 2 - 9, "Reset votes", TFT_DARKGREY);
  Serial.printf("access point %s at %s\n", NETWORK, WiFi.softAPIP().toString().c_str());
}

void loop() {
  dns.processNextRequest();
  web.handleClient();
  static char line[16];
  static int len;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      line[len] = 0;
      if (!strcmp(line, "shot")) screenshot();
      if (!strcmp(line, "log")) logging = !logging;
      len = 0;
    } else if (len < 15) line[len++] = c;
  }
  M5.update();
  auto t = M5.Touch.getDetail();
  if (t.wasClicked() && t.y >= BTN_Y) {
    if (t.x < W / 2) { useDefault((defaultIndex + 1) % N_DEFAULTS); newPoll(); }   // a one-off: back to the first
    else { nVotes = 0; changed = true; }
  }
  static uint32_t last;
  if (changed || millis() - last > 2000) {  // and every 2 s, for the connected count
    changed = false;
    last = millis();
    drawResults();
  }
  delay(2);
}
