
#include <Arduino.h>

// =============================================
// TESTE DO SENSOR LM393
// ESP32 - GPIO 34
// =============================================

#define SENSOR_PIN 34

int estadoAnterior = -1;

void setup() {

  Serial.begin(115200);

  // GPIO 34 é somente entrada
  pinMode(SENSOR_PIN, INPUT);

  delay(500);

  estadoAnterior = digitalRead(SENSOR_PIN);

  Serial.println();
  Serial.println("==============================");
  Serial.println("   TESTE DO SENSOR LM393");
  Serial.println("==============================");

  Serial.print("Estado inicial: ");
  Serial.println(estadoAnterior == HIGH ? "HIGH (1)" : "LOW (0)");

  Serial.println("Monitorando alteracoes...");
}

void loop() {

  int estadoAtual = digitalRead(SENSOR_PIN);

  if (estadoAtual != estadoAnterior) {

    Serial.print("Sensor mudou para: ");

    if (estadoAtual == HIGH) {
      Serial.println("HIGH (1)");
    } else {
      Serial.println("LOW (0)");
    }

    estadoAnterior = estadoAtual;
  }

  delay(5);
}
