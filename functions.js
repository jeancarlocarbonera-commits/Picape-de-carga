
let socket = null;
let timerReconexao = null;
let reconexaoAtiva = true;
let conexaoSolicitada = false;

function atualizarStatus(texto, estado = 'offline') {
  const statusEl = document.getElementById('status');
  if (!statusEl) return;

  statusEl.textContent = texto;
  statusEl.className = `status-badge status-${estado}`;
}

function atualizarBotaoConexao() {
  const btnConectar = document.getElementById('btn-conectar');
  if (!btnConectar) return;

  btnConectar.textContent = conexaoSolicitada
    ? 'Desconectar'
    : 'Conectar';

  btnConectar.setAttribute(
    'aria-pressed',
    String(conexaoSolicitada)
  );
}

function conectarWebSocket() {
  if (!conexaoSolicitada || !reconexaoAtiva || document.hidden) {
    return;
  }

  if (
    socket &&
    (
      socket.readyState === WebSocket.OPEN ||
      socket.readyState === WebSocket.CONNECTING
    )
  ) {
    return;
  }

  if (timerReconexao) {
    clearTimeout(timerReconexao);
    timerReconexao = null;
  }

  atualizarStatus('Conectando…', 'connecting');

  const endereco =
    `ws://${CONFIG.ESP_HOST}:${CONFIG.PORTA}/`;

  try {
    socket = new WebSocket(endereco);
  } catch (erro) {
    socket = null;

    console.error('Falha ao iniciar WebSocket:', erro);

    atualizarStatus('Falha na conexão', 'offline');

    agendarReconexao();

    return;
  }

  const conexaoAtual = socket;

  conexaoAtual.addEventListener('open', () => {
    if (socket !== conexaoAtual) return;

    atualizarStatus('ESP conectada', 'online');

    enviarComando('movimento', 0);
    enviarComando('direcao', 0);
  });

  // =============================================
  // RECEBER MENSAGENS DA ESP32
  // =============================================

  conexaoAtual.addEventListener('message', (evento) => {

    if (typeof evento.data !== 'string') return;

    // NOVA TELEMETRIA: RPM DO MOTOR M4

    const prefixoRPM = 'telemetria:rpm:';

    if (evento.data.startsWith(prefixoRPM)) {

      const rpm = Number(
        evento.data.slice(prefixoRPM.length)
      );

      if (Number.isFinite(rpm) && rpm >= 0) {

        window.dispatchEvent(
          new CustomEvent('telemetriaMotor', {
            detail: {
              motor: 'M4',
              rpm: rpm
            }
          })
        );

      }

      return;
    }

    // STATUS EXISTENTE DA ESP32

    if (evento.data.startsWith('status:')) {
      console.info('ESP32:', evento.data);
    }

  });

  conexaoAtual.addEventListener('error', (erro) => {

    console.warn('Erro no WebSocket:', erro);

    atualizarStatus(
      'Verifique Wi-Fi/permissão',
      'offline'
    );

  });

  conexaoAtual.addEventListener('close', () => {

    if (socket !== conexaoAtual) return;

    socket = null;

    // Sem conexão, não mostrar RPM antigo.

    window.dispatchEvent(
      new CustomEvent('telemetriaMotor', {
        detail: {
          motor: 'M4',
          rpm: null
        }
      })
    );

    atualizarStatus('Desconectado', 'offline');

    agendarReconexao();

  });

}

// =============================================
// RECONEXAO AUTOMATICA
// =============================================

function agendarReconexao() {

  if (
    !conexaoSolicitada ||
    !reconexaoAtiva ||
    document.hidden ||
    timerReconexao
  ) {
    return;
  }

  timerReconexao = setTimeout(() => {

    timerReconexao = null;

    conectarWebSocket();

  }, CONFIG.RECONNECT_MS);

}

// =============================================
// INICIAR CONEXAO
// =============================================

function iniciarConexao() {

  conexaoSolicitada = true;

  reconexaoAtiva = true;

  atualizarBotaoConexao();

  conectarWebSocket();

}

// =============================================
// ALTERNAR CONEXAO
// =============================================

function alternarConexao() {

  if (conexaoSolicitada) {

    conexaoSolicitada = false;

    atualizarBotaoConexao();

    pausarConexao();

    atualizarStatus('Desconectado', 'offline');

  } else {

    iniciarConexao();

  }

}

// =============================================
// ENVIAR COMANDOS
// =============================================

function enviarComando(tipo, valor) {

  if (!socket || socket.readyState !== WebSocket.OPEN) {
    return false;
  }

  try {

    socket.send(`${tipo}:${valor}`);

    return true;

  } catch (erro) {

    console.warn(
      'Não foi possível enviar o comando:',
      erro
    );

    return false;

  }

}

function enviarEstadoControle(movimento, direcao) {

  enviarComando('movimento', movimento);

  enviarComando('direcao', direcao);

}

// =============================================
// PAUSAR CONEXAO
// =============================================

function pausarConexao() {

  reconexaoAtiva = false;

  if (timerReconexao) {

    clearTimeout(timerReconexao);

    timerReconexao = null;

  }

  enviarEstadoControle(0, 0);

  window.dispatchEvent(
    new CustomEvent('telemetriaMotor', {
      detail: {
        motor: 'M4',
        rpm: null
      }
    })
  );

  if (socket) {

    const conexao = socket;

    socket = null;

    try {

      conexao.close();

    } catch (erro) {

      console.debug('Erro ao fechar conexão:', erro);

    }

  }

  atualizarStatus('Pausado', 'offline');

}

// =============================================
// REATIVAR CONEXAO
// =============================================

function reativarConexao() {

  if (!conexaoSolicitada) return;

  reconexaoAtiva = true;

  conectarWebSocket();

}

// =============================================
// ENCERRAR CONTROLES
// =============================================

function encerrarConexao() {

  enviarEstadoControle(0, 0);

}

atualizarBotaoConexao();
