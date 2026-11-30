#include <WiFi.h>
#include <PubSubClient.h>
#include "DHTesp.h"
#include <ArduinoJson.h>

#define DEBUG_STRING "["+String(pcTaskGetName(NULL))+" - "+String(__FUNCTION__)+"():"+String(__LINE__)+"] "

// >>> AJUSTAR: nombre del estudiante
const String NOMBRE = "Ivan Perez";

// >>> AJUSTAR: topics (se les añade el hostname al final)
const String PREFIJO_TOPIC_TOKEN  = "infsim-7k3q/examen/token/";   // WOKWI/simulador (en el examen: "examen/token/")
const String PREFIJO_TOPIC_CONFIG = "infsim-7k3q/examen/config/";  // WOKWI/simulador (en el examen: "examen/config/")
const String PREFIJO_TOPIC_ENVIO  = "infsim-7k3q/examen/envio/";   // WOKWI/simulador (en el examen: "examen/envio/")

// >>> AJUSTAR: campo del mensaje de petición de token
const char* CAMPO_PETICION = "nombre";

// >>> AJUSTAR: campos del mensaje de configuración recibido
const char* CAMPO_TOKEN = "token";
const char* CAMPO_TEMP  = "temp";
const char* CAMPO_HUM   = "hum";

// >>> AJUSTAR: campos del mensaje de envío
const char* CAMPO_SENSOR    = "sensor";
const char* CAMPO_ENV_TEMP  = "temp";
const char* CAMPO_ENV_HUM   = "hum";
const char* CAMPO_NOMBRE    = "nombre";
const char* CAMPO_MAC       = "MAC";
const char* CAMPO_IP        = "IP";
const char* CAMPO_ALARMA    = "alarma";

// >>> AJUSTAR: tiempos (ms)
const unsigned long PERIODO_MUESTREO_MS = 5000;
const unsigned long PERIODO_ENVIO_MS    = 30000;
const unsigned long REINTENTO_TOKEN_MS  = 5000;

// >>> AJUSTAR: pin del DHT11
#define DHT_PIN 4

// >>> AJUSTAR: WiFi y broker
const char* ssid        = "Wokwi-GUEST";   // WOKWI (en el examen: "infind")
const char* password    = "";              // WOKWI (en el examen: "1518wifi")
const char* mqtt_server = "broker.hivemq.com";  // WOKWI: broker publico (en el examen: "iot.ac.uma.es")
const int   mqtt_port   = 1883;
const char* mqtt_user   = NULL;   // WOKWI: sin usuario (en el examen: "infind")
const char* mqtt_pass   = NULL;   // WOKWI: sin clave (en el examen: "zancudo")

WiFiClient   wClient;
PubSubClient mqtt_client(wClient);
DHTesp       dht;

String ID_PLACA;
String topic_token, topic_config, topic_envio;

volatile bool autenticado = false;
String token = "";
float umbral_temp = 100.0;
float umbral_hum  = 100.0;

#define PRIO_MQTT   1
#define PRIO_SENSOR 2

SemaphoreHandle_t semConfigRecibida;
SemaphoreHandle_t mutexMqtt;

void conecta_wifi() {
  Serial.println(DEBUG_STRING + "Conectando a " + String(ssid));
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    vTaskDelay(pdMS_TO_TICKS(200));
    Serial.print(".");
  }
  Serial.println();
  Serial.println(DEBUG_STRING + "WiFi OK. IP: " + WiFi.localIP().toString() + "  MAC: " + WiFi.macAddress());
}

void pide_token() {
  JsonDocument json;
  json[CAMPO_PETICION] = NOMBRE;
  String mensaje;
  serializeJson(json, mensaje);
  bool ok = mqtt_client.publish(topic_token.c_str(), mensaje.c_str());
  Serial.println(DEBUG_STRING + (ok ? "Peticion de token -> " : "ERROR peticion -> ") + topic_token + " " + mensaje);
}

void conecta_mqtt() {
  while (!mqtt_client.connected()) {
    Serial.println(DEBUG_STRING + "Conectando a MQTT...");
    if (mqtt_client.connect(ID_PLACA.c_str(), mqtt_user, mqtt_pass)) {
      Serial.println(DEBUG_STRING + "Conectado al broker");
      mqtt_client.subscribe(topic_config.c_str());
      Serial.println(DEBUG_STRING + "Suscrito a " + topic_config);
    } else {
      Serial.println(DEBUG_STRING + "Fallo rc=" + String(mqtt_client.state()) + ", reintento en 5 s");
      vTaskDelay(pdMS_TO_TICKS(5000));
    }
  }
}

void procesa_mensaje(char* topic, byte* payload, unsigned int length) {
  String mensaje = "";
  for (unsigned int i = 0; i < length; i++) mensaje += (char)payload[i];
  Serial.println(DEBUG_STRING + "Recibido [" + String(topic) + "] " + mensaje);

  if (String(topic) != topic_config) return;

  JsonDocument json;
  DeserializationError error = deserializeJson(json, mensaje);
  if (error) {
    Serial.println(DEBUG_STRING + "JSON no valido: " + String(error.c_str()));
    return;
  }
  if (json[CAMPO_TOKEN].isNull()) {
    Serial.println(DEBUG_STRING + "Falta el token");
    return;
  }

  token = json[CAMPO_TOKEN].as<String>();
  if (json[CAMPO_TEMP].is<float>()) umbral_temp = json[CAMPO_TEMP].as<float>();
  if (json[CAMPO_HUM].is<float>())  umbral_hum  = json[CAMPO_HUM].as<float>();

  Serial.println(DEBUG_STRING + "Token=" + token + "  umbral_temp=" + String(umbral_temp) + "  umbral_hum=" + String(umbral_hum));

  if (!autenticado) {
    autenticado = true;
    xSemaphoreGive(semConfigRecibida);
  }
}

void taskMQTT(void *pvParameters) {
  conecta_wifi();

  ID_PLACA     = String(WiFi.getHostname());
  topic_token  = PREFIJO_TOPIC_TOKEN  + ID_PLACA;
  topic_config = PREFIJO_TOPIC_CONFIG + ID_PLACA;
  topic_envio  = PREFIJO_TOPIC_ENVIO  + ID_PLACA;
  Serial.println(DEBUG_STRING + "Hostname: " + ID_PLACA);

  mqtt_client.setServer(mqtt_server, mqtt_port);
  mqtt_client.setBufferSize(1024);
  mqtt_client.setCallback(procesa_mensaje);

  unsigned long ultima_peticion = 0;

  while (true) {
    xSemaphoreTake(mutexMqtt, portMAX_DELAY);

    if (WiFi.status() != WL_CONNECTED) conecta_wifi();
    if (!mqtt_client.connected())      conecta_mqtt();

    if (!autenticado && (ultima_peticion == 0 || millis() - ultima_peticion >= REINTENTO_TOKEN_MS)) {
      ultima_peticion = millis();
      pide_token();
    }

    mqtt_client.loop();
    xSemaphoreGive(mutexMqtt);
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

bool publica(const String &topic, const String &mensaje) {
  bool ok = false;
  if (xSemaphoreTake(mutexMqtt, pdMS_TO_TICKS(1000)) == pdTRUE) {
    ok = mqtt_client.publish(topic.c_str(), mensaje.c_str());
    xSemaphoreGive(mutexMqtt);
  }
  Serial.println(DEBUG_STRING + (ok ? "Publicado " : "ERROR publicando ") + topic + " " + mensaje);
  return ok;
}

String crea_mensaje(float temp, float hum, bool alarma) {
  JsonDocument json;
  json[CAMPO_TOKEN] = token;
  json[CAMPO_SENSOR][CAMPO_ENV_TEMP] = temp;
  json[CAMPO_SENSOR][CAMPO_ENV_HUM]  = hum;
  json[CAMPO_NOMBRE] = NOMBRE;
  json[CAMPO_MAC]    = WiFi.macAddress();
  json[CAMPO_IP]     = WiFi.localIP().toString();
  json[CAMPO_ALARMA] = alarma;
  String mensaje;
  serializeJson(json, mensaje);
  return mensaje;
}

void taskSensor(void *pvParameters) {
  Serial.println(DEBUG_STRING + "Esperando token y umbrales...");
  xSemaphoreTake(semConfigRecibida, portMAX_DELAY);
  Serial.println(DEBUG_STRING + "Configuracion recibida, empiezo a medir");

  TickType_t ultimo_despertar = xTaskGetTickCount();
  unsigned long ultimo_envio = millis();

  while (true) {
    TempAndHumidity lectura = dht.getTempAndHumidity();

    if (dht.getStatus() != DHTesp::ERROR_NONE) {
      Serial.println(DEBUG_STRING + "Fallo DHT11: " + String(dht.getStatusString()));
    } else {
      float temp = lectura.temperature;
      float hum  = lectura.humidity;
      bool alarma = (temp > umbral_temp) || (hum > umbral_hum);

      Serial.println(DEBUG_STRING + "T=" + String(temp, 1) + " H=" + String(hum, 1) + (alarma ? "  -> ALARMA" : "  -> normal"));

      if (alarma || millis() - ultimo_envio >= PERIODO_ENVIO_MS) {
        publica(topic_envio, crea_mensaje(temp, hum, alarma));
        ultimo_envio = millis();
      }
    }

    vTaskDelayUntil(&ultimo_despertar, pdMS_TO_TICKS(PERIODO_MUESTREO_MS));
  }
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println();

  dht.setup(DHT_PIN, DHTesp::DHT22   /* WOKWI solo tiene DHT22 (en el examen: DHT11) */);

  semConfigRecibida = xSemaphoreCreateBinary();
  mutexMqtt         = xSemaphoreCreateMutex();

  xTaskCreate(taskMQTT,   "MQTT",   6144, NULL, PRIO_MQTT,   NULL);
  xTaskCreate(taskSensor, "Sensor", 6144, NULL, PRIO_SENSOR, NULL);

  vTaskDelete(NULL);
}

void loop() {
}
