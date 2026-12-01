#include <WiFi.h>
#include <WebServer.h>
#include <ELECHOUSE_CC1101_SRC_DRV.h>

// --- Pin Definitions ---
#define CC1101_GDO0 25
#define CC1101_CS   5
#define CC1101_SCK  18
#define CC1101_MOSI 23
#define CC1101_MISO 19
#define BUTTON_PIN  33  // Physical toggle button (connects to GND)

// --- RGB LED Settings ---
// Set to true if your RGB LED is Common Cathode (HIGH = ON). 
// Set to false if your RGB LED is Common Anode (LOW = ON).
#define COMMON_CATHODE true 

#define LED_R 4
#define LED_G 16
#define LED_B 17

// Helper macros for clean logic regardless of LED type
#define LED_ON  (COMMON_CATHODE ? HIGH : LOW)
#define LED_OFF (COMMON_CATHODE ? LOW : HIGH)

// --- WiFi & Web Server Settings ---
const char* ap_ssid = "㋡";
const char* ap_password = "p5yb3rn4ut"; 
WebServer server(80);

// --- Jammer Settings ---
float currentFrequency = 433.92;
bool isJamming = false;

// --- Stealth Mode Setting ---
bool stealthMode = false; // When true, disables all RGB LED output

// --- Button Debounce Variables ---
bool lastButtonState = HIGH;
bool currentButtonState = HIGH;
unsigned long lastDebounceTime = 0;
const unsigned long debounceDelay = 50;

// --- Function Prototypes ---
void startJamming();
void stopJamming();
void handleRoot();
void handleStatus();
void handleToggle();
void handleFrequency();
void handleStealth();
void updateLED();

// --- Compact Retro Terminal HTML UI ---
const char* htmlPage = R"rawliteral(
<!DOCTYPE html><html><head><meta name="viewport" content="width=device-width, initial-scale=1">
<title>SubGHz Terminal</title>
<style>
body{background:#000;color:#0f0;font-family:'Courier New',monospace;padding:10px;text-align:center;margin:0}
.box{border:2px solid #0f0;padding:15px;max-width:400px;margin:0 auto;box-shadow:0 0 15px rgba(0,255,0,0.2)}
.on{color:#f00;text-shadow:0 0 8px #f00;animation:b 1s infinite}
.off{color:#0f0}
@keyframes b{50%{opacity:0.5}}
input,select,button{background:#000;color:#0f0;border:1px solid #0f0;padding:10px;font-family:monospace;font-size:1em;width:100%;margin:5px 0;box-sizing:border-box}
button{cursor:pointer;text-transform:uppercase}
button:hover{background:#0f0;color:#000}
.preset-btns{display:flex;gap:5px;margin:5px 0}
.preset-btns button{flex:1;margin:0;padding:8px;font-size:0.9em}
.log{text-align:left;font-size:0.85em;margin-top:15px;border-top:1px dashed #0f0;padding-top:10px;height:100px;overflow-y:auto;color:#0a0}
</style></head><body>
<div class="box">
<h1>SubGHz Jammer v1.0</h1>
<h2 id="st" class="off">STANDBY</h2>
<label>TARGET FREQUENCY (MHz):</label>
<input type="number" id="fq" value="433.92" step="0.01" min="300" max="928">
<div class="preset-btns">
  <button onclick="setFreq(315.00)">315</button>
  <button onclick="setFreq(433.92)">433.92</button>
  <button onclick="setFreq(868.00)">868</button>
  <button onclick="setFreq(915.00)">915</button>
</div>
<button id="btn" onclick="tj()">[ ACTIVATE ]</button>
<button id="stlBtn" onclick="ts()">[ STEALTH: OFF ]</button>
<div class="log" id="log">> System initialized...<br>> Waiting for input...<br></div>
</div>
<script>
let lastKnownJammingState = null;
let isTyping = false;
const fqInput = document.getElementById('fq');

// Prevent background updates from overwriting while user is typing
fqInput.addEventListener('focus', () => { isTyping = true; });
fqInput.addEventListener('blur', () => { isTyping = false; cf(); });

function us(){
  fetch('/status').then(r=>r.json()).then(d=>{
    let currentJammingState = d.j;
    document.getElementById('st').innerText = currentJammingState ? 'ACTIVE' : 'STANDBY';
    document.getElementById('st').className = currentJammingState ? 'on' : 'off';
    document.getElementById('btn').innerText = currentJammingState ? '[ DEACTIVATE ]' : '[ ACTIVATE ]';
    
    // ONLY update the input value if the user is NOT currently typing in it
    if (!isTyping) {
      fqInput.value = d.f;
    }
    
    document.getElementById('stlBtn').innerText = d.s ? '[ STEALTH: ON ]' : '[ STEALTH: OFF ]';
    if (lastKnownJammingState !== null && lastKnownJammingState !== currentJammingState) {
      let msg = currentJammingState ? '> Jamming initiated.<br>' : '> Jamming terminated.<br>';
      document.getElementById('log').innerHTML += msg;
      document.getElementById('log').scrollTop = 9999;
    }
    lastKnownJammingState = currentJammingState;
  })
}
function tj(){
  fetch('/toggle',{method:'POST'}).then(()=>{us();})
}
function cf(){
  let f = fqInput.value;
  if(f === '') return; // Prevent sending empty requests if box is cleared
  fetch('/frequency?freq='+f).then(()=>{
    us();
    document.getElementById('log').innerHTML += '> Frequency set to '+f+' MHz<br>';
    document.getElementById('log').scrollTop = 9999;
  })
}
function setFreq(val) {
  fqInput.value = val;
  cf();
}
function ts(){
  fetch('/stealth',{method:'POST'}).then(()=>{
    us();
    document.getElementById('log').innerHTML += '> Stealth mode toggled.<br>';
    document.getElementById('log').scrollTop = 9999;
  })
}
setInterval(us, 1000);
us();
</script></body></html>
)rawliteral";

void setup() {
  Serial.begin(115200);
  
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  
  // Initialize RGB LED pins
  pinMode(LED_R, OUTPUT);
  pinMode(LED_G, OUTPUT);
  pinMode(LED_B, OUTPUT);
  updateLED(); // Set initial color based on default frequency

  ELECHOUSE_cc1101.setSpiPin(CC1101_SCK, CC1101_MISO, CC1101_MOSI, CC1101_CS);
  ELECHOUSE_cc1101.setGDO0(CC1101_GDO0);
  ELECHOUSE_cc1101.Init();
  ELECHOUSE_cc1101.setModulation(2);
  ELECHOUSE_cc1101.setMHZ(currentFrequency);
  ELECHOUSE_cc1101.setRxBW(270.0);
  ELECHOUSE_cc1101.setDeviation(0);
  ELECHOUSE_cc1101.setPA(12);
  ELECHOUSE_cc1101.SetRx();

  WiFi.softAP(ap_ssid, ap_password);
  Serial.println("AP Started: " + String(ap_ssid));
  Serial.print("IP Address: ");
  Serial.println(WiFi.softAPIP());

  server.on("/", handleRoot);
  server.on("/status", handleStatus);
  server.on("/toggle", HTTP_POST, handleToggle);
  server.on("/frequency", HTTP_GET, handleFrequency);
  server.on("/stealth", HTTP_POST, handleStealth);
  server.begin();
  Serial.println("HTTP Server Started");
}

void loop() {
  int reading = digitalRead(BUTTON_PIN);
  if (reading != lastButtonState) {
    lastDebounceTime = millis();
  }
  if ((millis() - lastDebounceTime) > debounceDelay) {
    if (reading != currentButtonState) {
      currentButtonState = reading;
      if (currentButtonState == LOW) { // Button pressed
        isJamming = !isJamming;
        if (isJamming) {
          startJamming();
          Serial.println("[PHYSICAL] Jammer: ON");
        } else {
          stopJamming();
          Serial.println("[PHYSICAL] Jammer: OFF");
        }
        updateLED(); // Update LED immediately on physical toggle
      }
    }
  }
  lastButtonState = reading;
  
  // Continuously update LED to handle the non-blocking blinking effect when jamming
  updateLED();
  
  server.handleClient();
}

// --- Web Server Handlers ---
void handleRoot() {
  server.send(200, "text/html", htmlPage);
}

void handleStatus() {
  String fStr = String(currentFrequency, 2);
  String json = "{\"j\":" + String(isJamming ? "true" : "false") + 
                ",\"f\":\"" + fStr + "\"," + 
                "\"s\":" + String(stealthMode ? "true" : "false") + "}";
  server.send(200, "application/json", json);
}

void handleToggle() {
  isJamming = !isJamming;
  if (isJamming) {
    startJamming();
    Serial.println("[WEB] Jammer: ON");
  } else {
    stopJamming();
    Serial.println("[WEB] Jammer: OFF");
  }
  updateLED(); // Update LED immediately on web toggle
  server.send(200, "text/plain", "OK");
}

void handleFrequency() {
  if (server.hasArg("freq")) {
    float newFreq = server.arg("freq").toFloat();
    
    // Allow any frequency within the CC1101 operational range
    if (newFreq >= 300.0 && newFreq <= 928.0) {
      currentFrequency = newFreq;
      Serial.print("[WEB] Frequency changed to: ");
      Serial.println(currentFrequency);
      
      if (isJamming) {
        stopJamming();
        delay(10);
        startJamming();
      }
      updateLED(); 
      server.send(200, "text/plain", "OK");
      return;
    }
  }
  server.send(400, "text/plain", "Invalid Frequency");
}

void handleStealth() {
  stealthMode = !stealthMode;
  updateLED(); // Apply LED state change immediately
  Serial.print("[WEB] Stealth Mode: ");
  Serial.println(stealthMode ? "ON" : "OFF");
  server.send(200, "text/plain", "OK");
}

// --- CC1101 Control Functions ---
void startJamming() {
  Serial.println("Starting jammer...");
  ELECHOUSE_cc1101.Init();
  ELECHOUSE_cc1101.setModulation(0); 
  ELECHOUSE_cc1101.setMHZ(currentFrequency);
  ELECHOUSE_cc1101.setPA(12);         
  ELECHOUSE_cc1101.setDeviation(0);
  ELECHOUSE_cc1101.setRxBW(270.0);
  ELECHOUSE_cc1101.SetTx();
  ELECHOUSE_cc1101.SpiWriteReg(0x3E, 0xFF); 
  ELECHOUSE_cc1101.SpiWriteReg(0x35, 0x60); 
}

void stopJamming() {
  Serial.println("Stopping jammer...");
  ELECHOUSE_cc1101.SpiWriteReg(0x35, 0x00);
  ELECHOUSE_cc1101.SetRx(); 
}

// --- RGB LED Control Function ---
void updateLED() {
  if (stealthMode) {
    digitalWrite(LED_R, LED_OFF);
    digitalWrite(LED_G, LED_OFF);
    digitalWrite(LED_B, LED_OFF);
    return;
  }

  int r = 0, g = 0, b = 0;

  if (currentFrequency >= 314.9 && currentFrequency <= 315.1) {
    r = 1; // Red
  } else if (currentFrequency >= 433.8 && currentFrequency <= 434.0) {
    g = 1; // Green
  } else if (currentFrequency >= 867.9 && currentFrequency <= 868.1) {
    b = 1; // Blue
  } else if (currentFrequency >= 914.9 && currentFrequency <= 915.1) {
    r = 1; b = 1; // Purple (Red + Blue)
  } else {
    r = 1; g = 1; b = 1; // White for custom/manual frequencies
  }

  if (isJamming) {
    if ((millis() / 500) % 2 == 0) {
      digitalWrite(LED_R, r ? LED_ON : LED_OFF);
      digitalWrite(LED_G, g ? LED_ON : LED_OFF);
      digitalWrite(LED_B, b ? LED_ON : LED_OFF);
    } else {
      digitalWrite(LED_R, LED_OFF);
      digitalWrite(LED_G, LED_OFF);
      digitalWrite(LED_B, LED_OFF);
    }
  } else {
    digitalWrite(LED_R, r ? LED_ON : LED_OFF);
    digitalWrite(LED_G, g ? LED_ON : LED_OFF);
    digitalWrite(LED_B, b ? LED_ON : LED_OFF);
  }
}
