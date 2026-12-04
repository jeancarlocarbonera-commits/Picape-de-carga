
#include <Arduino.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include <WebSocketsServer.h>
#include <math.h>
#include <stdlib.h>

// =============================================
// REDE WI-FI
// =============================================

static const char *WIFI_SSID = "Carrinho_ESP";
static const char *WIFI_PASSWORD = "12345678password";

static const char *MDNS_HOST = "carrinho-esp";

static constexpr uint16_t WEBSOCKET_PORT = 81;
static constexpr uint32_t COMMAND_TIMEOUT_MS = 650;

// =============================================
// SENSOR ENCODER LM393 — MOTOR M4
// =============================================

static constexpr uint8_t SENSOR_ENCODER_PIN = 34;
static constexpr uint16_t PULSOS_POR_VOLTA = 20;
static constexpr uint32_t INTERVALO_TELEMETRIA_MS = 500;

static portMUX_TYPE encoderMux = portMUX_INITIALIZER_UNLOCKED;

volatile uint32_t pulsosEncoder = 0;

uint32_t ultimaTelemetriaMs = 0;

// =============================================
// PINOS DOS MOTORES
// =============================================

// DRV8833 1 - DIANTEIROS

#define M1_IN1 25
#define M1_IN2 26

#define M2_IN1 27
#define M2_IN2 14

// DRV8833 2 - TRASEIROS

#define M3_IN1 16
#define M3_IN2 17

#define M4_IN1 18
#define M4_IN2 19

// =============================================
// CONFIGURACAO DOS MOTORES
// =============================================

#define PWM_MAXIMO 255
#define ZONA_MORTA 5

#define M1_INVERTIDO false
#define M2_INVERTIDO false
#define M3_INVERTIDO false
#define M4_INVERTIDO false

// =============================================
// ESTRUTURA DOS MOTORES
// =============================================

struct Motor {
  int in1;
  int in2;
  bool invertido;
  const char *nome;
};

Motor motores[4] = {
  {M1_IN1, M1_IN2, M1_INVERTIDO, "Dianteiro esquerdo"},
  {M2_IN1, M2_IN2, M2_INVERTIDO, "Dianteiro direito"},
  {M3_IN1, M3_IN2, M3_INVERTIDO, "Traseiro esquerdo"},
  {M4_IN1, M4_IN2, M4_INVERTIDO, "Traseiro direito"}
};

// =============================================
// WEBSOCKET E ESTADOS
// =============================================

WebSocketsServer webSocket(WEBSOCKET_PORT);

int movimentoPercentual = 0;
int direcaoGraus = 0;

uint32_t ultimoComandoMs = 0;

bool clienteConectado = false;
bool recebeuComando = false;
bool mdnsIniciado = false;

// =============================================
// CONTAGEM DO ENCODER DO MOTOR M4
// =============================================

void IRAM_ATTR contarPulsoEncoder() {

  portENTER_CRITICAL_ISR(&encoderMux);

  pulsosEncoder++;

  portEXIT_CRITICAL_ISR(&encoderMux);

}

// =============================================
// LIMITAR VALORES
// =============================================

static int limitar(int valor, int minimo, int maximo) {

  if (valor < minimo) return minimo;
  if (valor > maximo) return maximo;

  return valor;
}

// =============================================
// PARAR UM MOTOR
// =============================================

void pararMotor(int indice) {

  analogWrite(motores[indice].in1, 0);
  analogWrite(motores[indice].in2, 0);

}

// =============================================
// CONTROLAR UM MOTOR
// =============================================

void controlarMotor(int indice, float velocidade) {

  Motor &motor = motores[indice];

  if (motor.invertido) {
    velocidade = -velocidade;
  }

  velocidade = constrain(
    velocidade,
    -100.0f,
    100.0f
  );

  if (fabsf(velocidade) < ZONA_MORTA) {

    pararMotor(indice);

    return;
  }

  int pwm = (int)roundf(
    fabsf(velocidade) * PWM_MAXIMO / 100.0f
  );

  pwm = limitar(pwm, 0, PWM_MAXIMO);

  if (velocidade > 0) {

    analogWrite(motor.in1, pwm);
    analogWrite(motor.in2, 0);

  } else {

    analogWrite(motor.in1, 0);
    analogWrite(motor.in2, pwm);

  }
}

// =============================================
// PARADA GERAL
// =============================================

void pararTodosMotores() {

  for (int i = 0; i < 4; i++) {
    pararMotor(i);
  }

}

// =============================================
// CALCULO DE DIRECAO DIFERENCIAL
// =============================================

struct MotorTargets {
  float esquerdo;
  float direito;
};

MotorTargets calcularAlvosDosMotores(
  int movimento,
  int direcao
) {

  const float acelerador =
    limitar(movimento, -100, 100) / 100.0f;

  const float esterco =
    limitar(direcao, -90, 90) / 90.0f;

  const float curva =
    fabsf(acelerador) * esterco;

  float esquerdo = acelerador + curva;
  float direito = acelerador - curva;

  const float pico = fmaxf(
    fabsf(esquerdo),
    fabsf(direito)
  );

  if (pico > 1.0f) {

    esquerdo /= pico;
    direito /= pico;

  }

  MotorTargets alvos;

  alvos.esquerdo = esquerdo * 100.0f;
  alvos.direito = direito * 100.0f;

  return alvos;
}

// =============================================
// APLICAR VELOCIDADES AOS QUATRO MOTORES
// =============================================

void aplicarAlvosAoDriver(
  float motorEsquerdo,
  float motorDireito
) {

  // LADO ESQUERDO
  controlarMotor(0, motorEsquerdo);
  controlarMotor(2, motorEsquerdo);

  // LADO DIREITO
  controlarMotor(1, motorDireito);
  controlarMotor(3, motorDireito);

}

// =============================================
// ATUALIZAR MOTORES
// =============================================

void atualizarMotores() {

  MotorTargets alvos = calcularAlvosDosMotores(
    movimentoPercentual,
    direcaoGraus
  );

  Serial.printf(
    "Movimento: %d%% | Direcao: %d graus | "
    "Esquerdo: %.0f%% | Direito: %.0f%%\n",
    movimentoPercentual,
    direcaoGraus,
    alvos.esquerdo,
    alvos.direito
  );

  aplicarAlvosAoDriver(
    alvos.esquerdo,
    alvos.direito
  );

}

// =============================================
// PARADA DE SEGURANCA
// =============================================

void pararCarrinho(const char *motivo) {

  movimentoPercentual = 0;
  direcaoGraus = 0;

  recebeuComando = false;

  pararTodosMotores();

  Serial.printf(
    "PARADA DE SEGURANCA: %s\n",
    motivo
  );

}

// =============================================
// PROCESSAR MENSAGENS DO PWA
// =============================================

bool processarMensagem(
  uint8_t numeroCliente,
  uint8_t *payload,
  size_t tamanho
) {

  if (tamanho == 0 || tamanho > 80) {
    return false;
  }

  String mensagem;

  mensagem.reserve(tamanho + 1);

  for (size_t i = 0; i < tamanho; i++) {
    mensagem += (char)payload[i];
  }

  mensagem.trim();

  int separador = mensagem.indexOf(':');

  if (
    separador <= 0 ||
    separador >= (int)mensagem.length() - 1
  ) {
    return false;
  }

  String tipo = mensagem.substring(0, separador);

  String textoValor =
    mensagem.substring(separador + 1);

  char *fim = nullptr;

  long valorLongo = strtol(
    textoValor.c_str(),
    &fim,
    10
  );

  if (
    fim == textoValor.c_str() ||
    *fim != '\0'
  ) {
    return false;
  }

  if (
    valorLongo < -100000 ||
    valorLongo > 100000
  ) {
    return false;
  }

  int valor = (int)valorLongo;

  if (tipo == "movimento") {

    movimentoPercentual = limitar(
      valor,
      -100,
      100
    );

  } else if (tipo == "direcao") {

    direcaoGraus = limitar(
      valor,
      -90,
      90
    );

  } else {

    return false;

  }

  ultimoComandoMs = millis();

  recebeuComando = true;

  atualizarMotores();

  webSocket.sendTXT(
    numeroCliente,
    "status:comando_recebido"
  );

  return true;

}

// =============================================
// EVENTOS WEBSOCKET
// =============================================

void eventoWebSocket(
  uint8_t numeroCliente,
  WStype_t tipo,
  uint8_t *payload,
  size_t tamanho
) {

  switch (tipo) {

    case WStype_CONNECTED:

      clienteConectado = true;

      pararCarrinho("novo cliente conectado");

      Serial.printf(
        "PWA conectado: cliente %u - %s\n",
        numeroCliente,
        webSocket.remoteIP(numeroCliente).toString().c_str()
      );

      webSocket.sendTXT(
        numeroCliente,
        "status:esp_pronta"
      );

      break;

    case WStype_DISCONNECTED:

      Serial.printf(
        "PWA desconectado: cliente %u\n",
        numeroCliente
      );

      clienteConectado = false;

      pararCarrinho("cliente desconectado");

      break;

    case WStype_TEXT:

      if (!processarMensagem(
        numeroCliente,
        payload,
        tamanho
      )) {

        Serial.println(
          "Mensagem invalida ou ignorada."
        );

      }

      break;

    default:
      break;

  }

}

// =============================================
// INICIALIZAR WI-FI
// =============================================

bool iniciarWiFi() {

  WiFi.mode(WIFI_AP);

  WiFi.setSleep(false);

  const bool redeCriada = WiFi.softAP(
    WIFI_SSID,
    WIFI_PASSWORD
  );

  if (!redeCriada) {

    Serial.println(
      "ERRO: nao foi possivel criar a rede Wi-Fi."
    );

    return false;

  }

  Serial.println();
  Serial.println("REDE WI-FI CRIADA!");

  Serial.printf(
    "SSID: %s\n",
    WIFI_SSID
  );

  Serial.printf(
    "Senha: %s\n",
    WIFI_PASSWORD
  );

  Serial.print("IP da ESP32 (diagnostico): ");

  Serial.println(WiFi.softAPIP());

  return true;

}

// =============================================
// INICIALIZAR mDNS
// =============================================

void iniciarMDNS() {

  Serial.println();
  Serial.println("INICIANDO mDNS...");

  mdnsIniciado = MDNS.begin(MDNS_HOST);

  if (!mdnsIniciado) {

    Serial.println(
      "ERRO: nao foi possivel iniciar mDNS."
    );

    Serial.println(
      "O acesso por hostname nao esta confirmado."
    );

    return;

  }

  Serial.println(
    "mDNS iniciado com sucesso!"
  );

  Serial.print("Hostname local: ");

  Serial.print(MDNS_HOST);

  Serial.println(".local");

  MDNS.addService("ws", "tcp", WEBSOCKET_PORT);

  Serial.println("Servico WebSocket anunciado!");

}

// =============================================
// INICIALIZAR WEBSOCKET
// =============================================

void iniciarWebSocket() {

  webSocket.begin();

  webSocket.onEvent(eventoWebSocket);

  Serial.println();

  Serial.printf(
    "WebSocket ativo na porta %u\n",
    WEBSOCKET_PORT
  );

}

// =============================================
// SETUP
// =============================================

void setup() {

  Serial.begin(115200);

  delay(300);

  Serial.println();

  Serial.println(
    "===================================="
  );

  Serial.println(
    "       CARRINHO 4WD - ESP32"
  );

  Serial.println(
    "===================================="
  );

  // CONFIGURAR OS MOTORES

  for (int i = 0; i < 4; i++) {

    pinMode(motores[i].in1, OUTPUT);

    pinMode(motores[i].in2, OUTPUT);

    pararMotor(i);

  }

  pararTodosMotores();

  Serial.println(
    "Motores inicializados e parados."
  );

  // INICIALIZAR SENSOR OPTICO DO MOTOR M4

  pinMode(SENSOR_ENCODER_PIN, INPUT);

  attachInterrupt(
    digitalPinToInterrupt(SENSOR_ENCODER_PIN),
    contarPulsoEncoder,
    FALLING
  );

  ultimaTelemetriaMs = millis();

  Serial.println(
    "Encoder LM393 do M4 inicializado no GPIO34."
  );

  Serial.printf(
    "Disco configurado com %u pulsos por volta.\n",
    (unsigned int)PULSOS_POR_VOLTA
  );

  // INICIAR WI-FI

  if (!iniciarWiFi()) {

    pararTodosMotores();

    return;

  }

  // INICIAR mDNS

  iniciarMDNS();

  // INICIAR WEBSOCKET

  iniciarWebSocket();

  Serial.println();

  Serial.println(
    "===================================="
  );

  Serial.println(
    "SISTEMA PRONTO!"
  );

  Serial.println(
    "Rede: Carrinho_ESP"
  );

  Serial.println(
    "Endereco WebSocket:"
  );

  Serial.println(
    "ws://carrinho-esp.local:81/"
  );

  Serial.println(
    "Aguardando conexao do PWA..."
  );

  Serial.println(
    "===================================="
  );

}

// =============================================
// TELEMETRIA DE RPM DO MOTOR M4
// =============================================

void atualizarTelemetriaRPM() {

  const uint32_t agora = millis();

  const uint32_t intervalo =
    agora - ultimaTelemetriaMs;

  if (intervalo < INTERVALO_TELEMETRIA_MS) {
    return;
  }

  uint32_t pulsos = 0;

  // Copia e zera o contador de forma segura
  // em relacao a interrupcao do sensor.

  portENTER_CRITICAL(&encoderMux);

  pulsos = pulsosEncoder;

  pulsosEncoder = 0;

  portEXIT_CRITICAL(&encoderMux);

  const float rpm =
    (pulsos * 60000.0f) /
    (PULSOS_POR_VOLTA * (float)intervalo);

  String mensagem = "telemetria:rpm:";

  mensagem += String(rpm, 1);

  if (clienteConectado) {

    webSocket.broadcastTXT(mensagem);

  }

  Serial.printf(
    "Encoder M4: %lu pulsos em %lu ms | RPM: %.1f\n",
    (unsigned long)pulsos,
    (unsigned long)intervalo,
    rpm
  );

  ultimaTelemetriaMs = agora;

}

// =============================================
// LOOP PRINCIPAL
// =============================================

void loop() {

  webSocket.loop();

  // Atualiza a leitura do encoder sem bloquear
  // os comandos de movimento.

  atualizarTelemetriaRPM();

  // PARADA AUTOMATICA POR PERDA DE COMANDOS

  if (
    clienteConectado &&
    recebeuComando &&
    (millis() - ultimoComandoMs > COMMAND_TIMEOUT_MS)
  ) {

    pararCarrinho(
      "tempo limite sem comandos do PWA"
    );

  }

  delay(2);

}
