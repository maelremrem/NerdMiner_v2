#define ESP_DRD_USE_SPIFFS true

// Include Libraries
//#include ".h"

#include <WiFi.h>

#include <WiFiManager.h>

#include "wManager.h"
#include "monitor.h"
#include "drivers/displays/display.h"
#include "drivers/storage/SDCard.h"
#include "drivers/storage/nvMemory.h"
#include "drivers/storage/storage.h"
#include "mining.h"
#include "timeconst.h"

#include <ArduinoJson.h>
#include <esp_flash.h>
#if defined(ESP32_2424S012)
#include <WebServer.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#endif


// Flag for saving data
bool shouldSaveConfig = false;

// Variables to hold data from custom textboxes
TSettings Settings;

// Define WiFiManager Object
WiFiManager wm;
extern monitor_data mMonitor;

nvMemory nvMem;

extern SDCard SDCrd;

String readCustomAPName() {
    Serial.println("DEBUG: Attempting to read custom AP name from flash at 0x3F0000...");
    
    // Leer directamente desde flash
    const size_t DATA_SIZE = 128;
    uint8_t buffer[DATA_SIZE + 1];
    memset(buffer, 0, DATA_SIZE); // Clear buffer
    
    // Leer desde 0x3F0000
    esp_err_t result = esp_flash_read(NULL, buffer, 0x3F0000, DATA_SIZE);
    if (result != ESP_OK) {
        Serial.printf("DEBUG: Flash read error: %s\n", esp_err_to_name(result));
        return "";
    }
    
    Serial.println("DEBUG: Successfully read from flash");
    String data = String((char*)buffer);
    
    // Debug: show raw data read
    // Do not dump unstructured flash bytes to the serial terminal.
    
    if (data.startsWith("WEBFLASHER_CONFIG:")) {
        Serial.println("DEBUG: Found WEBFLASHER_CONFIG marker");
        String jsonPart = data.substring(18); // Después del marcador "WEBFLASHER_CONFIG:"
        
        Serial.printf("DEBUG: JSON part: '%s'\n", jsonPart.c_str());
        
        DynamicJsonDocument doc(256);
        DeserializationError error = deserializeJson(doc, jsonPart);
        
        if (error == DeserializationError::Ok) {
            Serial.println("DEBUG: JSON parsed successfully");
            
            if (doc.containsKey("apname")) {
                String customAP = doc["apname"].as<String>();
                customAP.trim();
                
                if (customAP.length() > 0 && customAP.length() < 32) {
                    Serial.printf("✅ Custom AP name from webflasher: %s\n", customAP.c_str());
                    return customAP;
                } else {
                    Serial.printf("DEBUG: AP name invalid length: %d\n", customAP.length());
                }
            } else {
                Serial.println("DEBUG: 'apname' key not found in JSON");
            }
        } else {
            Serial.printf("DEBUG: JSON parse error: %s\n", error.c_str());
        }
    } else {
        Serial.println("DEBUG: WEBFLASHER_CONFIG marker not found - no custom config");
    }
    
    Serial.println("DEBUG: Using default AP name");
    return "";
}

void saveConfigCallback()
// Callback notifying us of the need to save configuration
{
    Serial.println("Should save config");
    shouldSaveConfig = true;    
    //wm.setConfigPortalBlocking(false);
}

/* void saveParamsCallback()
// Callback notifying us of the need to save configuration
{
    Serial.println("Should save config");
    shouldSaveConfig = true;
    nvMem.saveConfig(&Settings);
} */

#if defined(ESP32_2424S012)
static void applyRoundWifiPower()
{
    const bool ok = WiFi.setTxPower(WIFI_POWER_8_5dBm);
    Serial.printf("[2424S012] Wi-Fi TX limit 8.5 dBm: %s\n", ok ? "OK" : "not applied");
}
#endif

void configModeCallback(WiFiManager* myWiFiManager)
// Called when config mode launched
{
#if defined(ESP32_2424S012)
    applyRoundWifiPower();
#endif
    Serial.println("Entered Configuration Mode");
    drawSetupScreen();
    Serial.print("Config SSID: ");
    Serial.println(myWiFiManager->getConfigPortalSSID());

    Serial.print("Config IP Address: ");
    Serial.println(WiFi.softAPIP());
}

void reset_configuration()
{
    Serial.println("Erasing Config, restarting");
    nvMem.deleteConfig();
    resetStat();
    wm.resetSettings();
    ESP.restart();
}

#if defined(ESP32_2424S012)
static void roundDhcpStatus()
{
    esp_netif_t* ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    if (!ap) {
        Serial.println("[2424S012] AP netif missing");
        return;
    }
    esp_netif_dhcp_status_t status;
    esp_err_t err = esp_netif_dhcps_get_status(ap, &status);
    if (err == ESP_OK && status != ESP_NETIF_DHCP_STARTED) {
        Serial.printf("[2424S012] DHCP start: %s\n", esp_err_to_name(esp_netif_dhcps_start(ap)));
        err = esp_netif_dhcps_get_status(ap, &status);
    }
    Serial.printf("[2424S012] DHCP: %s\n",
                  err == ESP_OK && status == ESP_NETIF_DHCP_STARTED ? "RUNNING" : "NOT RUNNING");
}

static bool waitRoundConnection()
{
    const unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 30000UL) delay(100);
    return WiFi.status() == WL_CONNECTED;
}

static void initRoundWifi(const char* apName)
{
    WiFi.persistent(true);
    WiFi.setAutoReconnect(false);
    WiFi.onEvent([](WiFiEvent_t) {
        Serial.println("[2424S012] AP client associated");
    }, ARDUINO_EVENT_WIFI_AP_STACONNECTED);
    WiFi.onEvent([](WiFiEvent_t) {
        Serial.println("[2424S012] AP client received DHCP lease");
    }, ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED);
    WiFi.onEvent([](WiFiEvent_t) {
        Serial.println("[2424S012] AP client disconnected");
    }, ARDUINO_EVENT_WIFI_AP_STADISCONNECTED);

    if (nvMem.loadConfig(&Settings)) {
        WiFi.mode(WIFI_STA);
        WiFi.setSleep(false);
        applyRoundWifiPower();
        WiFi.begin();
        if (waitRoundConnection()) {
            WiFi.setAutoReconnect(true);
            Serial.println("[2424S012] Connected: " + WiFi.localIP().toString());
            return;
        }
        Serial.println("[2424S012] Saved Wi-Fi unavailable; starting setup");
    }

    mMonitor.NerdStatus = NM_waitingConfig;
    drawSetupScreen();

    for (;;) {
        WiFi.mode(WIFI_OFF);
        delay(300);
        if (!WiFi.mode(WIFI_AP)) {
            Serial.println("[2424S012] WIFI_AP mode failed");
            delay(1000);
            continue;
        }
        WiFi.setSleep(false);
        applyRoundWifiPower();

        const esp_err_t protocol = esp_wifi_set_protocol(WIFI_IF_AP, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G);
        Serial.printf("[2424S012] AP 802.11b/g only: %s\n", esp_err_to_name(protocol));
        if (!WiFi.softAP(apName, DEFAULT_WIFIPW, 1, 0, 4)) {
            Serial.println("[2424S012] softAP failed");
            delay(1000);
            continue;
        }

        delay(250);
        applyRoundWifiPower();
        Serial.printf("[2424S012] AP: %s, IP: %s, channel: %d, TX: %.2f dBm\n",
                      WiFi.softAPSSID().c_str(), WiFi.softAPIP().toString().c_str(),
                      WiFi.channel(), static_cast<int>(WiFi.getTxPower()) / 4.0);
        wifi_config_t apConfig{};
        if (esp_wifi_get_config(WIFI_IF_AP, &apConfig) == ESP_OK)
            Serial.printf("[2424S012] Hidden SSID: %u\n", apConfig.ap.ssid_hidden);
        roundDhcpStatus();

        String ssid, password;
        TSettings candidate = Settings;
        bool submitted = false;
        WebServer server(80);
        server.on("/", HTTP_GET, [&]() {
            Serial.println("[2424S012] HTTP GET /");
            server.send(200, "text/html", R"HTML(<!doctype html><html lang="en"><meta name="viewport" content="width=device-width,initial-scale=1"><title>NerdMiner setup</title><style>body{font:16px system-ui;max-width:420px;margin:24px auto;padding:0 16px}label{display:block;margin:12px 0}input:not([type=checkbox]){box-sizing:border-box;width:100%;padding:10px}button{padding:12px;width:100%}</style><h2>NerdMiner setup</h2><form action="/save" method="post"><label>Wi-Fi SSID<input name="ssid" required maxlength="32"></label><label>Wi-Fi password<input name="password" type="password" maxlength="64"></label><label>Bitcoin address<input name="wallet" required maxlength="79"></label><label>Pool<input name="pool" value="public-pool.io" required maxlength="79"></label><label>Port<input name="port" type="number" value="3333" min="1" max="65535" required></label><label>Pool password<input name="poolpass" value="x" maxlength="79"></label><label>UTC offset<input name="timezone" type="number" value="1" min="-12" max="14" required></label><label><input type="checkbox" name="stats"> Save mining statistics</label><button>Connect and save</button></form></html>)HTML");
        });
        server.on("/health", HTTP_GET, [&]() {
            server.send(200, "text/plain", "NerdMiner HTTP OK");
        });
        server.on("/save", HTTP_POST, [&]() {
            const String newSsid = server.arg("ssid");
            const String newPassword = server.arg("password");
            const String wallet = server.arg("wallet");
            const String pool = server.arg("pool");
            const String poolPass = server.arg("poolpass");
            const long port = server.arg("port").toInt();
            const long zone = server.arg("timezone").toInt();
            if (!newSsid.length() || newSsid.length() > 32 || newPassword.length() > 64 ||
                (newPassword.length() && newPassword.length() < 8) ||
                !wallet.length() || wallet.length() >= sizeof(candidate.BtcWallet) ||
                !pool.length() || pool.length() > 79 || poolPass.length() >= sizeof(candidate.PoolPassword) ||
                port < 1 || port > 65535 || zone < -12 || zone > 14) {
                server.send(400, "text/plain", "Invalid configuration. Return to setup and retry.");
                return;
            }
            ssid = newSsid;
            password = newPassword;
            candidate.PoolAddress = pool;
            strlcpy(candidate.BtcWallet, wallet.c_str(), sizeof(candidate.BtcWallet));
            strlcpy(candidate.PoolPassword, poolPass.c_str(), sizeof(candidate.PoolPassword));
            candidate.PoolPort = port;
            candidate.Timezone = zone;
            candidate.saveStats = server.hasArg("stats");
            server.send(200, "text/plain", "Connecting to Wi-Fi. If the connection fails, reconnect to NerdMinerAP and retry.");
            submitted = true;
        });
        server.onNotFound([&]() {
            server.sendHeader("Location", "http://192.168.4.1/");
            server.send(302, "text/plain", "");
        });
        server.begin();
        Serial.printf("[2424S012] HTTP ready on port 80; heap=%u\n", ESP.getFreeHeap());
        Serial.println("[2424S012] USB setup: send CONFIG followed by a JSON object and newline.");
        String usbLine;
        bool usbOverflow = false;
        unsigned long lastLog = millis();
        while (!submitted) {
            server.handleClient();
            while (Serial.available() && !submitted) {
                const char ch = static_cast<char>(Serial.read());
                if (ch == '\r') continue;
                if (ch != '\n') {
                    if (usbLine.length() < 1024 && !usbOverflow) usbLine += ch;
                    else usbOverflow = true;
                    continue;
                }
                if (!usbOverflow && usbLine.startsWith("CONFIG ")) {
                    StaticJsonDocument<768> doc;
                    const auto error = deserializeJson(doc, usbLine.c_str() + 7);
                    if (!error) {
                        const String newSsid = doc["ssid"] | "";
                        const String newPassword = doc["password"] | "";
                        const String wallet = doc["wallet"] | "";
                        const String pool = doc["pool"] | DEFAULT_POOLURL;
                        const String poolPass = doc["poolpass"] | DEFAULT_POOLPASS;
                        const int port = doc["port"] | DEFAULT_POOLPORT;
                        const int zone = doc["timezone"] | DEFAULT_TIMEZONE;
                        if (newSsid.length() && newSsid.length() <= 32 &&
                            newPassword.length() <= 64 &&
                            (!newPassword.length() || newPassword.length() >= 8) &&
                            wallet.length() && wallet.length() < sizeof(candidate.BtcWallet) &&
                            pool.length() && pool.length() <= 79 &&
                            poolPass.length() < sizeof(candidate.PoolPassword) &&
                            port >= 1 && port <= 65535 && zone >= -12 && zone <= 14) {
                            ssid = newSsid;
                            password = newPassword;
                            candidate.PoolAddress = pool;
                            strlcpy(candidate.BtcWallet, wallet.c_str(), sizeof(candidate.BtcWallet));
                            strlcpy(candidate.PoolPassword, poolPass.c_str(), sizeof(candidate.PoolPassword));
                            candidate.PoolPort = port;
                            candidate.Timezone = zone;
                            candidate.saveStats = doc["stats"] | false;
                            submitted = true;
                            Serial.println("[2424S012] USB configuration accepted; connecting to Wi-Fi");
                        } else {
                            Serial.println("[2424S012] Invalid USB configuration fields");
                        }
                    } else {
                        Serial.println("[2424S012] Invalid USB JSON");
                    }
                } else if (usbOverflow) {
                    Serial.println("[2424S012] USB configuration too long");
                }
                usbLine = "";
                usbOverflow = false;
            }
            if (millis() - lastLog >= 10000UL) {
                lastLog = millis();
                Serial.printf("[2424S012] Portal alive: clients=%u heap=%u\n",
                              WiFi.softAPgetStationNum(), ESP.getFreeHeap());
                roundDhcpStatus();
            }
            delay(10);
        }

        delay(750);
        server.stop();
        WiFi.mode(WIFI_OFF);
        delay(300);
        WiFi.mode(WIFI_STA);
        WiFi.setSleep(false);
        applyRoundWifiPower();
        WiFi.begin(ssid.c_str(), password.c_str());
        if (waitRoundConnection()) {
            if (nvMem.saveConfig(&candidate)) {
                Settings = candidate;
                WiFi.setAutoReconnect(true);
                Serial.println("[2424S012] Connected: " + WiFi.localIP().toString());
                return;
            }
            Serial.println("[2424S012] Could not save settings; reopening portal");
        } else {
            Serial.println("[2424S012] Wi-Fi connection failed; reopening portal");
        }
    }
}
#endif

void init_WifiManager()
{
#ifdef MONITOR_SPEED
    Serial.begin(MONITOR_SPEED);
#else
    Serial.begin(115200);
#endif //MONITOR_SPEED
    //Serial.setTxTimeoutMs(10);
    
    // Check for custom AP name from flasher config, otherwise use default
    String customAPName = readCustomAPName();
    const char* apName = customAPName.length() > 0 ? customAPName.c_str() : DEFAULT_SSID;

#if defined(ESP32_2424S012)
    initRoundWifi(apName);
    return;
#endif

    //Init pin 15 to eneble 5V external power (LilyGo bug)
#ifdef PIN_ENABLE5V
    pinMode(PIN_ENABLE5V, OUTPUT);
    digitalWrite(PIN_ENABLE5V, HIGH);
#endif

    // Change to true when testing to force configuration every time we run
    bool forceConfig = false;

#if defined(PIN_BUTTON_2)
    // Check if button2 is pressed to enter configMode with actual configuration
    if (!digitalRead(PIN_BUTTON_2)) {
        Serial.println(F("Button pressed to force start config mode"));
        forceConfig = true;
        wm.setBreakAfterConfig(true); //Set to detect config edition and save
    }
#endif
    // Explicitly set WiFi mode
#if defined(ESP32_2424S012)
    // Reapply after either interface starts, including WiFiManager AP transitions.
    WiFi.onEvent([](WiFiEvent_t event) {
        applyRoundWifiPower();
    }, ARDUINO_EVENT_WIFI_STA_START);
    WiFi.onEvent([](WiFiEvent_t event) {
        applyRoundWifiPower();
    }, ARDUINO_EVENT_WIFI_AP_START);
#endif
    WiFi.mode(WIFI_STA);
#if defined(ESP32_2424S012)
    applyRoundWifiPower();
#endif

    if (!nvMem.loadConfig(&Settings))
    {
        //No config file on internal flash.
        if (SDCrd.loadConfigFile(&Settings))
        {
            //Config file on SD card.
            SDCrd.SD2nvMemory(&nvMem, &Settings); // reboot on success.          
        }
        else
        {
            //No config file on SD card. Starting wifi config server.
            forceConfig = true;
        }
    };
    
    // Free the memory from SDCard class 
    SDCrd.terminate();
    
    // Reset settings (only for development)
    //wm.resetSettings();

    //Set dark theme
    //wm.setClass("invert"); // dark theme

    // Set config save notify callback
    wm.setSaveConfigCallback(saveConfigCallback);
    wm.setSaveParamsCallback(saveConfigCallback);

    // Set callback that gets called when connecting to previous WiFi fails, and enters Access Point mode
    wm.setAPCallback(configModeCallback);    

    //Advanced settings
    wm.setConfigPortalBlocking(false); //Hacemos que el portal no bloquee el firmware
    wm.setConnectTimeout(40); // how long to try to connect for before continuing
    wm.setConfigPortalTimeout(180); // auto close configportal after n seconds
    // wm.setCaptivePortalEnable(false); // disable captive portal redirection
    // wm.setAPClientCheck(true); // avoid timeout if client connected to softap
    //wm.setTimeout(120);
    //wm.setConfigPortalTimeout(120); //seconds

    // Custom elements

    // Text box (String) - 80 characters maximum
    WiFiManagerParameter pool_text_box("Poolurl", "Pool url", Settings.PoolAddress.c_str(), 80);

    // Need to convert numerical input to string to display the default value.
    char convertedValue[6];
    sprintf(convertedValue, "%d", Settings.PoolPort);

    // Text box (Number) - 7 characters maximum
    WiFiManagerParameter port_text_box_num("Poolport", "Pool port", convertedValue, 7);

    // Text box (String) - 80 characters maximum
    //WiFiManagerParameter password_text_box("Poolpassword", "Pool password (Optional)", Settings.PoolPassword, 80);

    // Text box (String) - 80 characters maximum
    WiFiManagerParameter addr_text_box("btcAddress", "Your BTC address", Settings.BtcWallet, 80);

  // Text box (Number) - 2 characters maximum
  char charZone[6];
  sprintf(charZone, "%d", Settings.Timezone);
  WiFiManagerParameter time_text_box_num("TimeZone", "TimeZone fromUTC (-12/+12)", charZone, 3);

  WiFiManagerParameter features_html("<hr><br><label style=\"font-weight: bold;margin-bottom: 25px;display: inline-block;\">Features</label>");

  char checkboxParams[24] = "type=\"checkbox\"";
  if (Settings.saveStats)
  {
    strcat(checkboxParams, " checked");
  }
  WiFiManagerParameter save_stats_to_nvs("SaveStatsToNVS", "Save mining statistics to flash memory.", "T", 2, checkboxParams, WFM_LABEL_AFTER);
  // Text box (String) - 80 characters maximum
  WiFiManagerParameter password_text_box("Poolpassword", "Pool password", Settings.PoolPassword, 80);

  // Add all defined parameters
  wm.addParameter(&pool_text_box);
  wm.addParameter(&port_text_box_num);
  wm.addParameter(&password_text_box);
  wm.addParameter(&addr_text_box);
  wm.addParameter(&time_text_box_num);
  wm.addParameter(&features_html);
  wm.addParameter(&save_stats_to_nvs);
  #if defined(ESP32_2432S028R) || defined(ESP32_2432S028_2USB)
  char checkboxParams2[24] = "type=\"checkbox\"";
  if (Settings.invertColors)
  {
    strcat(checkboxParams2, " checked");
  }
  WiFiManagerParameter invertColors("inverColors", "Invert Display Colors (if the colors looks weird)", "T", 2, checkboxParams2, WFM_LABEL_AFTER);
  wm.addParameter(&invertColors);
  #endif
  #if defined(ESP32_2432S028R) || defined(ESP32_2432S028_2USB)
    char brightnessConvValue[2];
    sprintf(brightnessConvValue, "%d", Settings.Brightness);
    // Text box (Number) - 3 characters maximum
    WiFiManagerParameter brightness_text_box_num("Brightness", "Screen backlight Duty Cycle (0-255)", brightnessConvValue, 3);
    wm.addParameter(&brightness_text_box_num);
  #endif

    Serial.println("AllDone: ");
    if (forceConfig)    
    {
        // Run if we need a configuration
        //No configuramos timeout al modulo
        wm.setConfigPortalBlocking(true); //Hacemos que el portal SI bloquee el firmware
        drawSetupScreen();
        mMonitor.NerdStatus = NM_Connecting;
        wm.startConfigPortal(apName, DEFAULT_WIFIPW);

        if (shouldSaveConfig)
        {
            //Could be break forced after edditing, so save new config
            Serial.println("failed to connect and hit timeout");
            Settings.PoolAddress = pool_text_box.getValue();
            Settings.PoolPort = atoi(port_text_box_num.getValue());
            strncpy(Settings.PoolPassword, password_text_box.getValue(), sizeof(Settings.PoolPassword));
            strncpy(Settings.BtcWallet, addr_text_box.getValue(), sizeof(Settings.BtcWallet));
            Settings.Timezone = atoi(time_text_box_num.getValue());
            //Serial.println(save_stats_to_nvs.getValue());
            Settings.saveStats = (strncmp(save_stats_to_nvs.getValue(), "T", 1) == 0);
            #if defined(ESP32_2432S028R) || defined(ESP32_2432S028_2USB)
                Settings.invertColors = (strncmp(invertColors.getValue(), "T", 1) == 0);
            #endif
            #if defined(ESP32_2432S028R) || defined(ESP32_2432S028_2USB)
                Settings.Brightness = atoi(brightness_text_box_num.getValue());
            #endif
            nvMem.saveConfig(&Settings);
            delay(3*SECOND_MS);
            //reset and try again, or maybe put it to deep sleep
            ESP.restart();            
        };
    }
    else
    {
        //Tratamos de conectar con la configuración inicial ya almacenada
        mMonitor.NerdStatus = NM_Connecting;
        // disable captive portal redirection
        wm.setCaptivePortalEnable(true); 
        wm.setConfigPortalBlocking(true);
        wm.setEnableConfigPortal(true);
        // if (!wm.autoConnect(Settings.WifiSSID.c_str(), Settings.WifiPW.c_str()))
        if (!wm.autoConnect(apName, DEFAULT_WIFIPW))
        {
            Serial.println("Failed to connect to configured WIFI, and hit timeout");
            if (shouldSaveConfig) {
                // Save new config            
                Settings.PoolAddress = pool_text_box.getValue();
                Settings.PoolPort = atoi(port_text_box_num.getValue());
                strncpy(Settings.PoolPassword, password_text_box.getValue(), sizeof(Settings.PoolPassword));
                strncpy(Settings.BtcWallet, addr_text_box.getValue(), sizeof(Settings.BtcWallet));
                Settings.Timezone = atoi(time_text_box_num.getValue());
                // Serial.println(save_stats_to_nvs.getValue());
                Settings.saveStats = (strncmp(save_stats_to_nvs.getValue(), "T", 1) == 0);
                #if defined(ESP32_2432S028R) || defined(ESP32_2432S028_2USB)
                Settings.invertColors = (strncmp(invertColors.getValue(), "T", 1) == 0);
                #endif
                #if defined(ESP32_2432S028R) || defined(ESP32_2432S028_2USB)
                Settings.Brightness = atoi(brightness_text_box_num.getValue());
                #endif
                nvMem.saveConfig(&Settings);
                vTaskDelay(2000 / portTICK_PERIOD_MS);      
            }        
            ESP.restart();                            
        } 
    }
    
    //Conectado a la red Wifi
    if (WiFi.status() == WL_CONNECTED) {
        //tft.pushImage(0, 0, MinerWidth, MinerHeight, MinerScreen);
        Serial.println("");
        Serial.println("WiFi connected");
        Serial.print("IP address: ");
        Serial.println(WiFi.localIP());


        // Lets deal with the user config values

        // Copy the string value
        Settings.PoolAddress = pool_text_box.getValue();
        //strncpy(Settings.PoolAddress, pool_text_box.getValue(), sizeof(Settings.PoolAddress));
        Serial.print("PoolString: ");
        Serial.println(Settings.PoolAddress);

        //Convert the number value
        Settings.PoolPort = atoi(port_text_box_num.getValue());
        Serial.print("portNumber: ");
        Serial.println(Settings.PoolPort);

        // Copy the string value
        strncpy(Settings.PoolPassword, password_text_box.getValue(), sizeof(Settings.PoolPassword));
        Serial.print("poolPassword: ");
        Serial.println(Settings.PoolPassword);

        // Copy the string value
        strncpy(Settings.BtcWallet, addr_text_box.getValue(), sizeof(Settings.BtcWallet));
        Serial.print("btcString: ");
        Serial.println(Settings.BtcWallet);

        //Convert the number value
        Settings.Timezone = atoi(time_text_box_num.getValue());
        Serial.print("TimeZone fromUTC: ");
        Serial.println(Settings.Timezone);

        #if defined(ESP32_2432S028R) || defined(ESP32_2432S028_2USB)
        Settings.invertColors = (strncmp(invertColors.getValue(), "T", 1) == 0);
        Serial.print("Invert Colors: ");
        Serial.println(Settings.invertColors);        
        #endif

        #if defined(ESP32_2432S028R) || defined(ESP32_2432S028_2USB)
        Settings.Brightness = atoi(brightness_text_box_num.getValue());
        Serial.print("Brightness: ");
        Serial.println(Settings.Brightness);
        #endif

    }

    // Lets deal with the user config values

    // Copy the string value
    Settings.PoolAddress = pool_text_box.getValue();
    //strncpy(Settings.PoolAddress, pool_text_box.getValue(), sizeof(Settings.PoolAddress));
    Serial.print("PoolString: ");
    Serial.println(Settings.PoolAddress);

    //Convert the number value
    Settings.PoolPort = atoi(port_text_box_num.getValue());
    Serial.print("portNumber: ");
    Serial.println(Settings.PoolPort);

    // Copy the string value
    strncpy(Settings.PoolPassword, password_text_box.getValue(), sizeof(Settings.PoolPassword));
    Serial.print("poolPassword: ");
    Serial.println(Settings.PoolPassword);

    // Copy the string value
    strncpy(Settings.BtcWallet, addr_text_box.getValue(), sizeof(Settings.BtcWallet));
    Serial.print("btcString: ");
    Serial.println(Settings.BtcWallet);

    //Convert the number value
    Settings.Timezone = atoi(time_text_box_num.getValue());
    Serial.print("TimeZone fromUTC: ");
    Serial.println(Settings.Timezone);

    #ifdef ESP32_2432S028R
    Settings.invertColors = (strncmp(invertColors.getValue(), "T", 1) == 0);
    Serial.print("Invert Colors: ");
    Serial.println(Settings.invertColors);
    #endif

    // Save the custom parameters to FS
    if (shouldSaveConfig)
    {
        nvMem.saveConfig(&Settings);
        #if defined(ESP32_2432S028R) || defined(ESP32_2432S028_2USB)
         if (Settings.invertColors) ESP.restart();                
        #endif
        #if defined(ESP32_2432S028R) || defined(ESP32_2432S028_2USB)
        if (Settings.Brightness != 250) ESP.restart();
        #endif
    }
}

//----------------- MAIN PROCESS WIFI MANAGER --------------
int oldStatus = 0;

void wifiManagerProcess() {

#if !defined(ESP32_2424S012)
    wm.process(); // avoid delays() in loop when non-blocking and other long running code
#endif

    int newStatus = WiFi.status();
    if (newStatus != oldStatus) {
        if (newStatus == WL_CONNECTED) {
            Serial.println("CONNECTED - Current ip: " + WiFi.localIP().toString());
        } else {
            Serial.print("[Error] - current status: ");
            Serial.println(newStatus);
        }
        oldStatus = newStatus;
    }
}
