  /*
 * =====================================================================
 *  EXAMEN MÍNIMOS - Ejercicio 2: ESP32 + DHT11 + MQTT + FreeRTOS
 *  Plantilla preparada siguiendo el estilo de mis prácticas
 *  (practica_freertos_ivan.ino + repo AndresCampus/esp32-freertos-mqtt-examples)
 * =====================================================================
 *
 *  QUÉ HACE:
 *   1. Conecta a WiFi (infind / 1518wifi) y al broker iot.ac.uma.es.
 *   2. AUTENTICACIÓN: publica la clave en TOPIC_AUTH_PUB y espera la
 *      respuesta en TOPIC_AUTH_SUB con el token y los umbrales máximos.
 *      Reintenta cada PERIODO_REINTENTO_AUTH ms hasta recibirla.
 *   3. Cuando está autenticado, la tarea del sensor (más prioritaria)
 *      lee el DHT11 cada PERIODO_PUBLICACION ms y publica:
 *        - mensaje periódico (estado normal o alarma) en TOPIC_DATOS
 *        - mensaje de alarma en TOPIC_ALARMA si supera algún umbral
 *      Todos con: token, temperatura, humedad, mac, ip, estado.
 *
 *  ANTES DE COMPILAR -> MIRA LA SECCIÓN "AJUSTAR EN EL EXAMEN".
 *
 *  Placa: Herramientas -> Placa -> "ESP32C3 Dev Module"
 *         (si no sale nada por el monitor serie: USB CDC On Boot -> Enabled)
 *  Monitor serie a 115200 baudios.
 *  Librerías: PubSubClient, ArduinoJson (v7), DHT sensor library for ESPx (DHTesp)
 *
 *  CONEXIÓN DHT11 (SIN ALIMENTAR LA PLACA, desconecta el USB al cablear):
 *   VCC -> 3V3   GND -> GND   DATA -> GPIO DHT_PIN (4 en la toma de contacto,
 *   5 en el ejemplo ESP-NOW: comprueba dónde está cableado tu sensor).
 *   ¡Cuidado con la polaridad! Al revés el sensor se calienta y se estropea.
 * =====================================================================
 */

#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include "DHTesp.h"

// Macro de depuración del profesor: [tarea - función():línea]
#define DEBUG_STRING "["+String(pcTaskGetName(NULL))+" - "+String(__FUNCTION__)+"():"+String(__LINE__)+"] "

// =====================================================================
//  >>>>>>>>>>>>>>>>>>>>>>  AJUSTAR EN EL EXAMEN  <<<<<<<<<<<<<<<<<<<<<<<
// =====================================================================
#define DHT_PIN   4          // GPIO del DATA del DHT11 (4 ó 5, mira tu montaje)
#define LED_PIN   8          // LED RGB integrado de la ESP32-C3 (GPIO 8)

// Clave que nos den en el enunciado para autenticarnos
const char* CLAVE_AUTENTICACION = "PON_AQUI_LA_CLAVE";

// Topics: se construyen en conecta_wifi() con ID_PLACA = WiFi.getHostname()
// (ej. "esp32c3-D6E6CC"). CAMBIA SOLO LA PARTE FINAL según el enunciado.
// Resultado: infind/<ID_PLACA>/<sufijo>
const char* SUFIJO_AUTH_PUB = "auth";            // aquí publicamos la clave
const char* SUFIJO_AUTH_SUB = "auth/respuesta";  // aquí llega token + umbrales
const char* SUFIJO_DATOS    = "datos";           // mensajes periódicos
const char* SUFIJO_ALARMA   = "alarma";          // mensajes de alarma

// Nombres de campos en el JSON de AUTENTICACIÓN que enviamos
const char* CAMPO_CLAVE = "clave";

#define PERIODO_PUBLICACION     30000   // ms entre envíos periódicos
#define PERIODO_REINTENTO_AUTH   5000   // ms entre reintentos de autenticación

// Valores por defecto si la respuesta no trae umbrales (se sobreescriben)
float umbral_temp = 30.0;
float umbral_hum  = 70.0;
// =====================================================================

// --- WiFi / MQTT (credenciales del laboratorio) ---
const String ssid        = "infind";
const String password    = "1518wifi";
const String mqtt_server = "iot.ac.uma.es";
const String mqtt_user   = "infind";
const String mqtt_pass   = "zancudo";

WiFiClient wClient;
PubSubClient mqtt_client(wClient);
DHTesp dht;

String ID_PLACA;
String topic_AUTH_PUB, topic_AUTH_SUB, topic_DATOS, topic_ALARMA;

// --- Estado de autenticación (lo escribe el callback MQTT) ---
volatile bool autenticado = false;
String token = "";

// --- FreeRTOS ---
#define PRIO_MQTT   1     // mantenimiento de conexión: prioridad baja
#define PRIO_SENSOR 2     // sensor: prioridad ALTA (lo pide siempre el enunciado)

SemaphoreHandle_t semAutenticado;  // binario: se abre al recibir el token
SemaphoreHandle_t mutexMqtt;       // protege el cliente MQTT (no es thread-safe)

inline void info_tarea_actual() {
  Serial.println(DEBUG_STRING+"Prioridad de tarea "+String(pcTaskGetName(NULL))+": "+String(uxTaskPriorityGet(NULL)));
}

// ---------------------------------------------------------------------
// Lee un número del JSON probando varios nombres de campo posibles.
// Así funciona aunque el profesor llame al umbral de otra forma.
// ---------------------------------------------------------------------
bool lee_numero(JsonVariantConst obj, const char* const claves[], int n, float &destino) {
  for (int i = 0; i < n; i++) {
    if (obj[claves[i]].is<float>()) { destino = obj[claves[i]].as<float>(); return true; }
    // por si viene como texto "30.5"
    if (obj[claves[i]].is<const char*>()) { destino = String(obj[claves[i]].as<const char*>()).toFloat(); return true; }
  }
  return false;
}

// ---------------------------------------------------------------------
// Callback MQTT: se ejecuta DENTRO de mqtt_client.loop() (tarea MQTT).
// NO publicar ni coger el mutex aquí (la tarea MQTT ya lo tiene).
// ---------------------------------------------------------------------
void procesa_mensaje(char* topic, byte* payload, unsigned int length) {
  String mensaje = "";
  for (unsigned int i = 0; i < length; i++) mensaje += (char)payload[i];
  Serial.println(DEBUG_STRING+"Mensaje recibido ["+String(topic)+"] "+mensaje);

  if (String(topic) == topic_AUTH_SUB) {
    JsonDocument json;
    DeserializationError error = deserializeJson(json, mensaje);
    if (error) {
      Serial.println(DEBUG_STRING+"Error deserializeJson(): "+String(error.c_str()));
      return;
    }

    // --- TOKEN (prueba varios nombres) ---
    const char* claves_token[] = {"token", "Token", "TOKEN", "auth_token", "id_token"};
    for (const char* c : claves_token) {
      if (!json[c].isNull()) { token = json[c].as<String>(); break; }
    }

    // --- UMBRALES: pueden venir sueltos o dentro de un objeto ---
    const char* k_temp[] = {"umbral_temp", "umbral_temperatura", "temp_max", "temperatura_max",
                            "max_temp", "temperatura", "temp", "t_max"};
    const char* k_hum[]  = {"umbral_hum", "umbral_humedad", "hum_max", "humedad_max",
                            "max_hum", "humedad", "hum", "h_max"};
    const char* k_obj[]  = {"umbrales", "umbral", "thresholds", "maximos", "max"};

    JsonVariantConst raiz = json.as<JsonVariantConst>();
    bool ok_t = lee_numero(raiz, k_temp, 8, umbral_temp);
    bool ok_h = lee_numero(raiz, k_hum,  8, umbral_hum);
    for (const char* o : k_obj) {                    // ¿vienen anidados?
      if (json[o].is<JsonObjectConst>()) {
        ok_t |= lee_numero(json[o], k_temp, 8, umbral_temp);
        ok_h |= lee_numero(json[o], k_hum,  8, umbral_hum);
      }
    }

    Serial.println(DEBUG_STRING+"Token: '"+token+"'  umbral_temp="+String(umbral_temp)+
                   (ok_t?"":" (por defecto)")+"  umbral_hum="+String(umbral_hum)+(ok_h?"":" (por defecto)"));

    if (token.length() > 0 && !autenticado) {
      autenticado = true;
      xSemaphoreGive(semAutenticado);   // desbloquea la tarea del sensor
      neopixelWrite(LED_PIN, 0, 20, 0); // LED verde suave = autenticado
    }
  }
}

// ---------------------------------------------------------------------
// Conexión WiFi
// ---------------------------------------------------------------------
void conecta_wifi() {
  Serial.println(DEBUG_STRING+"Conectando a "+ssid);
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    vTaskDelay(pdMS_TO_TICKS(100));
    Serial.print(".");
  }
  Serial.println();
  Serial.println(DEBUG_STRING+"WiFi conectada, IP: "+WiFi.localIP().toString()+"  MAC: "+WiFi.macAddress());
}

// ---------------------------------------------------------------------
// Publica la petición de autenticación (llamar con el mutex cogido
// o antes de que arranque la tarea del sensor)
// ---------------------------------------------------------------------
void pide_autenticacion() {
  JsonDocument json;
  String mensaje;
  json[CAMPO_CLAVE] = CLAVE_AUTENTICACION;
  json["id"]  = ID_PLACA;
  json["mac"] = WiFi.macAddress();
  json["ip"]  = WiFi.localIP().toString();
  serializeJson(json, mensaje);
  bool ok = mqtt_client.publish(topic_AUTH_PUB.c_str(), mensaje.c_str());
  Serial.println(DEBUG_STRING+(ok ? "Petición de autenticación " : "ERROR publicando autenticación ")+
                 topic_AUTH_PUB+" -> "+mensaje);
}

// ---------------------------------------------------------------------
// Conexión MQTT (se suscribe al topic de respuesta de autenticación)
// ---------------------------------------------------------------------
void conecta_mqtt() {
  while (!mqtt_client.connected()) {
    Serial.println(DEBUG_STRING+"Intentando conexión MQTT...");
    // clientId fijo = hostname de la placa (no aleatorio, ver página IMPORTANTE del CV)
    if (mqtt_client.connect(ID_PLACA.c_str(), mqtt_user.c_str(), mqtt_pass.c_str())) {
      Serial.println(DEBUG_STRING+"Conectado a broker: "+mqtt_server);
      mqtt_client.subscribe(topic_AUTH_SUB.c_str());
      // ¡OJO! suscribirse ANTES de pedir el token, si no la respuesta se pierde
    } else {
      Serial.println(DEBUG_STRING+"ERROR: "+String(mqtt_client.state())+", reintento en 5 s");
      vTaskDelay(pdMS_TO_TICKS(5000));
    }
  }
}

// ---------------------------------------------------------------------
// TAREA 1: mantener WiFi/MQTT, autenticarse y ejecutar mqtt_client.loop()
// ---------------------------------------------------------------------
void taskMQTTService(void *pvParameters) {
  info_tarea_actual();
  conecta_wifi();

  ID_PLACA       = String(WiFi.getHostname());
  topic_AUTH_PUB = "infind/"+ID_PLACA+"/"+SUFIJO_AUTH_PUB;
  topic_AUTH_SUB = "infind/"+ID_PLACA+"/"+SUFIJO_AUTH_SUB;
  topic_DATOS    = "infind/"+ID_PLACA+"/"+SUFIJO_DATOS;
  topic_ALARMA   = "infind/"+ID_PLACA+"/"+SUFIJO_ALARMA;
  Serial.println(DEBUG_STRING+"Identificador placa : "+ID_PLACA);
  Serial.println(DEBUG_STRING+"Topic auth (pub)    : "+topic_AUTH_PUB);
  Serial.println(DEBUG_STRING+"Topic auth (sub)    : "+topic_AUTH_SUB);
  Serial.println(DEBUG_STRING+"Topic datos         : "+topic_DATOS);
  Serial.println(DEBUG_STRING+"Topic alarma        : "+topic_ALARMA);

  mqtt_client.setServer(mqtt_server.c_str(), 1883);
  mqtt_client.setBufferSize(512);           // mensajes JSON largos
  mqtt_client.setCallback(procesa_mensaje);
  conecta_mqtt();

  unsigned long ultima_peticion = 0;

  while (true) {
    xSemaphoreTake(mutexMqtt, portMAX_DELAY);
    if (WiFi.status() != WL_CONNECTED) conecta_wifi();
    if (!mqtt_client.connected()) conecta_mqtt();

    // Mientras no estemos autenticados, pedimos el token periódicamente
    if (!autenticado && (ultima_peticion == 0 || millis() - ultima_peticion >= PERIODO_REINTENTO_AUTH)) {
      ultima_peticion = millis();
      pide_autenticacion();
    }

    mqtt_client.loop();                      // aquí se ejecuta procesa_mensaje()
    xSemaphoreGive(mutexMqtt);
    vTaskDelay(pdMS_TO_TICKS(10));           // ceder CPU
  }
}

// ---------------------------------------------------------------------
// Publica con el mutex (desde la tarea del sensor)
// ---------------------------------------------------------------------
bool publica(const String &topic, const String &mensaje) {
  bool ok = false;
  if (xSemaphoreTake(mutexMqtt, pdMS_TO_TICKS(1000)) == pdTRUE) {
    ok = mqtt_client.publish(topic.c_str(), mensaje.c_str());
    xSemaphoreGive(mutexMqtt);
  }
  Serial.println(DEBUG_STRING+(ok ? "Publicado " : "ERROR al publicar ")+topic+" -> "+mensaje);
  return ok;
}

// ---------------------------------------------------------------------
// TAREA 2: leer DHT11 y publicar cada PERIODO_PUBLICACION (prioridad alta)
// ---------------------------------------------------------------------
void taskSensor(void *pvParameters) {
  info_tarea_actual();
  Serial.println(DEBUG_STRING+"Esperando autenticación (semáforo)...");
  xSemaphoreTake(semAutenticado, portMAX_DELAY);
  Serial.println(DEBUG_STRING+"Autenticado, empiezan los envíos periódicos");

  const TickType_t periodo = pdMS_TO_TICKS(PERIODO_PUBLICACION);
  TickType_t ultimo_despertar = xTaskGetTickCount();

  while (true) {
    TempAndHumidity datos = dht.getTempAndHumidity();

    if (dht.getStatus() != DHTesp::ERROR_NONE) {
      Serial.println(DEBUG_STRING+"Error DHT11: "+String(dht.getStatusString()));
    } else {
      bool alarma_t = datos.temperature > umbral_temp;
      bool alarma_h = datos.humidity    > umbral_hum;
      bool alarma   = alarma_t || alarma_h;

      // ---------- Mensaje periódico ----------
      JsonDocument json;
      String mensaje;
      json["token"]       = token;
      json["temperatura"] = serialized(String(datos.temperature, 1)); // 1 decimal
      json["humedad"]     = serialized(String(datos.humidity, 1));
      json["mac"]         = WiFi.macAddress();
      json["ip"]          = WiFi.localIP().toString();
      json["estado"]      = alarma ? "alarma" : "normal";
      serializeJson(json, mensaje);
      publica(topic_DATOS, mensaje);

      // ---------- Mensaje de alarma ----------
      if (alarma) {
        JsonDocument jal;
        String mal;
        jal["token"]       = token;
        jal["temperatura"] = serialized(String(datos.temperature, 1));
        jal["humedad"]     = serialized(String(datos.humidity, 1));
        jal["mac"]         = WiFi.macAddress();
        jal["ip"]          = WiFi.localIP().toString();
        jal["estado"]      = "alarma";
        jal["alarma_temperatura"] = alarma_t;
        jal["alarma_humedad"]     = alarma_h;
        jal["umbral_temp"] = umbral_temp;
        jal["umbral_hum"]  = umbral_hum;
        serializeJson(jal, mal);
        publica(topic_ALARMA, mal);
        neopixelWrite(LED_PIN, 40, 0, 0);    // LED rojo = alarma
      } else {
        neopixelWrite(LED_PIN, 0, 20, 0);    // LED verde = normal
      }
    }

    // Periodo exacto de 30 s (no acumula el tiempo de ejecución)
    vTaskDelayUntil(&ultimo_despertar, periodo);
  }
}

// ---------------------------------------------------------------------
// SETUP: crea semáforos y tareas y se elimina a sí misma
// ---------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println();
  neopixelWrite(LED_PIN, 0, 0, 0);

  dht.setup(DHT_PIN, DHTesp::DHT11);

  semAutenticado = xSemaphoreCreateBinary();
  mutexMqtt      = xSemaphoreCreateMutex();
  info_tarea_actual();

  xTaskCreate(taskMQTTService, "MQTT Service", 6144, NULL, PRIO_MQTT,   NULL);
  xTaskCreate(taskSensor,      "Sensor",       6144, NULL, PRIO_SENSOR, NULL);

  Serial.println(DEBUG_STRING+"Setup terminado, esperando conexión y autenticación...");
  vTaskDelete(NULL);   // elimina loopTask: loop() no se ejecuta
}

void loop() {
  // vacío: todo lo hacen las tareas FreeRTOS
}
