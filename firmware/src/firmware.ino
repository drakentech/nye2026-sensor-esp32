#include <WiFi.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <Adafruit_AM2320.h>
#include <Preferences.h>
#include <esp_wifi.h>
#include "secrets.h"

// --- Pins (ESP32-S3) ---
const int I2C_SDA = 8;
const int I2C_SCL = 9;
const int RELAY_PIN = 4;

// --- MQTT Topics ---
const char* topic_get_temp = "/sensors/get/esp001/temperature";
const char* topic_get_hum  = "/sensors/get/esp001/humidity";
const char* topic_get_fan  = "/sensors/get/esp001/fan";
const char* topic_get_sp   = "/sensors/get/esp001/setpoint";
const char* topic_get_hys  = "/sensors/get/esp001/hysteresis";

const char* topic_set_sp   = "/sensors/set/esp001/setpoint";
const char* topic_set_hys  = "/sensors/set/esp001/hysteresis";

// --- State Variables ---
float setpoint;     
float hysteresis;    
bool fanState = false;

float currentTemp = 0.0;
float currentHum = 0.0;

unsigned long lastTempRead = 0;
unsigned long lastMqttReconnect = 0;
unsigned long lastPublish = 0;

WiFiClient espClient;
PubSubClient client(espClient);
Adafruit_AM2320 am2320 = Adafruit_AM2320();
Preferences preferences; // Create Preferences instance

// --- Function Prototypes ---
void setup_wifi();
void mqtt_callback(char* topic, byte* payload, unsigned int length);
void reconnect_mqtt();
void publish_all();
void control_fan();

void setup() {
  Serial.begin(115200);
  
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW);
  preferences.begin("thermostat", false);
  
  setpoint = preferences.getFloat("setpoint", 25.0);
  hysteresis = preferences.getFloat("hysteresis", 1.0);
  
  Serial.printf("Loaded Setpoint: %.2f, Hysteresis: %.2f\n", setpoint, hysteresis);

  Wire.begin(I2C_SDA, I2C_SCL);
  am2320.begin();

  setup_wifi();
  
  client.setServer(mqtt_server, mqtt_port);
  client.setCallback(mqtt_callback);
}

void loop() {
  unsigned long now = millis();

  if (WiFi.status() == WL_CONNECTED) {
    if (!client.connected()) {
      if (now - lastMqttReconnect > 5000) {
        lastMqttReconnect = now;
        reconnect_mqtt();
      }
    } else {
      client.loop();
    }
  }

  if (now - lastTempRead > 2000) { 
    lastTempRead = now;
    
    currentTemp = am2320.readTemperature();
    currentHum = am2320.readHumidity();

    if (!isnan(currentTemp)) {
      control_fan();
    } else {
      Serial.println("Failed to read from AM2320 sensor!");
    }
  }

  if (now - lastPublish > 10000 && client.connected()) {
    lastPublish = now;
    publish_all();
  }
}

void control_fan() {
  bool oldState = fanState;

  if (currentTemp > (setpoint + hysteresis)) {
    fanState = true;
  } else if (currentTemp < (setpoint - hysteresis)) {
    fanState = false;
  }

  digitalWrite(RELAY_PIN, fanState ? HIGH : LOW);

  if (fanState != oldState && client.connected()) {
    client.publish(topic_get_fan, fanState ? "1" : "0", true);
    Serial.printf("Fan state changed: %s\n", fanState ? "ON" : "OFF");
  }
}

void setup_wifi() {
  Serial.print("Initializing WiFi...");

  WiFi.mode(WIFI_STA);
  WiFi.setMinSecurity(WIFI_AUTH_WPA_PSK);
  wifi_config_t conf;
  esp_wifi_get_config(WIFI_IF_STA, &conf);
  conf.sta.pmf_cfg.capable = true;
  conf.sta.pmf_cfg.required = false;
  esp_wifi_set_config(WIFI_IF_STA, &conf);
  WiFi.begin(ssid, password);
}

void reconnect_mqtt() {
  Serial.print("Attempting MQTT connection...");
  String clientId = "ESP32FanController-";
  clientId += String(random(0xffff), HEX);
  
  if (client.connect(clientId.c_str())) {
    Serial.println("connected");
    
    client.subscribe(topic_set_sp);
    client.subscribe(topic_set_hys);
    
    publish_all();
  } else {
    Serial.print("failed, rc=");
    Serial.println(client.state());
  }
}

void mqtt_callback(char* topic, byte* payload, unsigned int length) {
  String message = "";
  for (int i = 0; i < length; i++) {
    message += (char)payload[i];
  }
  
  float newValue = message.toFloat();

  if (String(topic) == topic_set_sp) {
    if (newValue != setpoint) {
      setpoint = newValue;
      preferences.putFloat("setpoint", setpoint); // Save to Flash
      Serial.printf("Setpoint updated and saved: %.2f\n", setpoint);
      client.publish(topic_get_sp, String(setpoint).c_str(), true);
    }
  } 
  else if (String(topic) == topic_set_hys) {
    if (newValue != hysteresis) {
      hysteresis = newValue;
      preferences.putFloat("hysteresis", hysteresis); // Save to Flash
      Serial.printf("Hysteresis updated and saved: %.2f\n", hysteresis);
      client.publish(topic_get_hys, String(hysteresis).c_str(), true);
    }
  }
  
  if (!isnan(currentTemp)) {
    control_fan(); 
  }
}

void publish_all() {
  if (!isnan(currentTemp)) {
    client.publish(topic_get_temp, String(currentTemp, 1).c_str());
  }
  if (!isnan(currentHum)) {
    client.publish(topic_get_hum, String(currentHum, 1).c_str());
  }
  
  client.publish(topic_get_fan, fanState ? "1" : "0", true);
  client.publish(topic_get_sp, String(setpoint, 1).c_str(), true);
  client.publish(topic_get_hys, String(hysteresis, 1).c_str(), true);
}
