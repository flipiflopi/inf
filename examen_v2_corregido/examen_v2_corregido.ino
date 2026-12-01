// Examen Ej2 (versión v2 del enunciado) - CORREGIDO
// Cambios respecto al .ino entregado (buscar "CORREGIDO"):
//  1) Los intervalos se leen de la configuración (sample_interval_s y periodic_interval_s)
//     en vez de usar 5 s y 25 s fijos ("los mensajes llegaban demasiado pronto").
//  2) El envío periódico lleva su propio reloj (no se reinicia con cada alarma) y sale
//     justo a los periodic_interval_s segundos, no en el siguiente muestreo.

#include <WiFi.h>
#include <PubSubClient.h>
#include "DHTesp.h"
#include <ArduinoJson.h>

#define DEBUG_STRING "["+String(pcTaskGetName(NULL))+" - "+String(__FUNCTION__)+"():"+String(__LINE__)+"] "

const String NOMBRE = "Ivan Pérez Peralta";

const String PREFIJO_TOPIC_TOKEN  = "examen/v2/solicitud/";
const String PREFIJO_TOPIC_CONFIG = "examen/v2/configura/";
const String PREFIJO_TOPIC_ENVIO  = "examen/v2/envio/";

const char* CAMPO_PETICION = "nombre";

const char* CAMPO_TOKEN = "token";
const char* CAMPO_TEMP  = "temp_max";
const char* CAMPO_HUM   = "hum_max";
const char* CAMPO_MUESTREO = "sample_interval_s";     // CORREGIDO: nuevo
const char* CAMPO_PERIODO  = "periodic_interval_s";   // CORREGIDO: nuevo
const char* CAMPO_MODO     = "modo";

const char* CAMPO_SENSOR    = "datos";
const char* CAMPO_ENV_TEMP  = "t";
const char* CAMPO_ENV_HUM   = "h";
const char* CAMPO_NOMBRE    = "nombre";
const char* CAMPO_MAC       = "MAC";
const char* CAMPO_IP        = "IP";
const char* CAMPO_ALARMA    = "alarma";

// CORREGIDO: ya no son const; son valores por defecto que se sobrescriben con la configuración
volatile unsigned long periodo_muestreo_ms = 5000;
volatile unsigned long periodo_envio_ms    = 30000;
const unsigned long REINTENTO_TOKEN_MS  = 5000;

#define DHT_PIN 4

const char* ssid        = "infind";
const char* password    = "1518wifi";
const char* mqtt_server = "iot.ac.uma.es";
const int   mqtt_port   = 1883;
const char* mqtt_user   = "infind";
const char* mqtt_pass   = "zancudo";

WiFiClient   wClient;
PubSubClient mqtt_client(wClient);
DHTesp       dht;

String ID_PLACA;
String topic_token, topic_config, topic_envio;

volatile bool autenticado = false;
String token = "";
float umbral_temp = 100.0;
float umbral_hum  = 100.0;
String modo_envio = "normal";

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
  json["id"] = ID_PLACA;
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

  // CORREGIDO: intervalos de la configuración (vienen en segundos -> ms)
  if (json[CAMPO_MUESTREO].is<float>() && json[CAMPO_MUESTREO].as<float>() > 0)
    periodo_muestreo_ms = json[CAMPO_MUESTREO].as<float>() * 1000;
  if (json[CAMPO_PERIODO].is<float>() && json[CAMPO_PERIODO].as<float>() > 0)
    periodo_envio_ms = json[CAMPO_PERIODO].as<float>() * 1000;

  if (!json[CAMPO_MODO].isNull()) {
    modo_envio = json[CAMPO_MODO].as<String>();
  }

  Serial.println(DEBUG_STRING + "Token=" + token + "  umbral_temp=" + String(umbral_temp) + "  umbral_hum=" + String(umbral_hum)
                 + "  muestreo=" + String(periodo_muestreo_ms) + "ms  periodico=" + String(periodo_envio_ms) + "ms  modo=" + modo_envio);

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
    if (WiFi.status() != WL_CONNECTED) conecta_wifi();
    if (!mqtt_client.connected())      conecta_mqtt();

    if (!autenticado && (ultima_peticion == 0 || millis() - ultima_peticion >= REINTENTO_TOKEN_MS)) {
      ultima_peticion = millis();
      pide_token();
    }

    mqtt_client.loop();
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
  json[CAMPO_MODO]   = modo_envio;
  String mensaje;
  serializeJson(json, mensaje);
  return mensaje;
}

// CORREGIDO: la tarea lleva dos "relojes" independientes:
//  - prox_muestreo: cada sample_interval_s lee el DHT11 y, si hay alarma, envía en el momento.
//  - prox_periodico: cada periodic_interval_s envía la última lectura si el modo es "normal"
//    o si la alarma sigue activa (en ese caso se envía sea cual sea el modo).
// Entre medias duerme justo hasta el más cercano de los dos, así cada envío sale a su hora.
void taskSensor(void *pvParameters) {
  Serial.println(DEBUG_STRING + "Esperando token y umbrales...");
  xSemaphoreTake(semConfigRecibida, portMAX_DELAY);
  Serial.println(DEBUG_STRING + "Configuracion recibida, empiezo a medir");

  unsigned long prox_muestreo  = millis();                     // primera lectura ya
  unsigned long prox_periodico = millis() + periodo_envio_ms;  // primer periódico a los X s

  float ultima_temp = 0, ultima_hum = 0;
  bool hay_lectura = false;

  while (true) {
    bool enviado_ahora = false;

    // --- Muestreo ---
    if ((long)(millis() - prox_muestreo) >= 0) {
      prox_muestreo += periodo_muestreo_ms;

      TempAndHumidity lectura = dht.getTempAndHumidity();
      if (dht.getStatus() != DHTesp::ERROR_NONE) {
        Serial.println(DEBUG_STRING + "Fallo DHT11: " + String(dht.getStatusString()));
      } else {
        ultima_temp = lectura.temperature;
        ultima_hum  = lectura.humidity;
        hay_lectura = true;
        bool alarma = (ultima_temp > umbral_temp) || (ultima_hum > umbral_hum);

        Serial.println(DEBUG_STRING + "T=" + String(ultima_temp, 1) + " H=" + String(ultima_hum, 1) + (alarma ? "  -> ALARMA" : "  -> normal"));

        if (alarma) {                      // alarma -> enviar inmediatamente (en ambos modos)
          publica(topic_envio, crea_mensaje(ultima_temp, ultima_hum, true));
          enviado_ahora = true;
        }
      }
    }

    // --- Envío periódico ---
    if ((long)(millis() - prox_periodico) >= 0) {
      prox_periodico += periodo_envio_ms;

      if (hay_lectura && !enviado_ahora) {
        bool alarma = (ultima_temp > umbral_temp) || (ultima_hum > umbral_hum);
        if (modo_envio != "eco" || alarma) {   // "eco" sin alarma -> se suprime
          publica(topic_envio, crea_mensaje(ultima_temp, ultima_hum, alarma));
        }
      }
    }

    // --- Dormir hasta el siguiente evento (el más cercano de los dos) ---
    long espera_m = (long)(prox_muestreo  - millis());
    long espera_p = (long)(prox_periodico - millis());
    long espera = min(espera_m, espera_p);
    if (espera > 0) vTaskDelay(pdMS_TO_TICKS(espera));
  }
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println();

  dht.setup(DHT_PIN, DHTesp::DHT11);

  semConfigRecibida = xSemaphoreCreateBinary();
  mutexMqtt         = xSemaphoreCreateMutex();

  xTaskCreate(taskMQTT,   "MQTT",   6144, NULL, PRIO_MQTT,   NULL);
  xTaskCreate(taskSensor, "Sensor", 6144, NULL, PRIO_SENSOR, NULL);

  vTaskDelete(NULL);
}

void loop() {
}
