function cp(name) {
  return getComputedStyle(document.documentElement).getPropertyValue(name).trim();
}
function initTerminal() {
  if (term) return;
  term = new Terminal({
    cursorBlink: true, fontSize: 13, cols: 80, rows: 20,
    fontFamily: 'Consolas, "Courier New", Courier, monospace',
    theme: {background: cp('--cp-bg-elevated'), foreground: cp('--cp-text')}
  });
  term.open($('term-container'));
  term.writeln('NuttX NSH: one session; click Connect. Python is not installed.');
  termDataSub = term.onData(function (data) {
    if (!termWs || termWs.readyState !== WebSocket.OPEN) {
      toast('Connect before typing', true);
    } else if (data.length > 128) {
      toast('Paste limit is 128 characters; upload longer scripts as .nsh files', true);
    } else { termWs.send(data); }
  });
}
function setTermStatus(text, ok) {
  $('term-status').textContent = text;
  $('term-status').style.color = 'var(' + (ok ? '--cp-success' : '--cp-text-muted') + ')';
}
function connectTerminal() {
  initTerminal();
  if (termWs && (termWs.readyState === WebSocket.OPEN ||
                 termWs.readyState === WebSocket.CONNECTING)) return;
  var socket = new WebSocket('ws://' + window.location.hostname + ':8080');
  termWs = socket;
  setTermStatus('Connecting...', false);
  var timeout = setTimeout(function () {
    if (termWs === socket && socket.readyState !== WebSocket.OPEN) {
      termQueue = [];
      socket.close();
      toast('Terminal connection timed out', true);
    }
  }, 5000);
  socket.onopen = function () {
    if (termWs !== socket) return;
    clearTimeout(timeout);
    termReady = true;
    setTermStatus('Connected', true);
    $('term-connect').style.display = 'none';
    $('term-disc').style.display = '';
    while (termQueue.length) socket.send(termQueue.shift());
  };
  socket.onmessage = function (event) {
    if (termWs === socket && typeof event.data === 'string') term.write(event.data);
  };
  socket.onclose = function () {
    clearTimeout(timeout);
    if (termWs !== socket) return;
    termReady = false;
    termQueue = [];
    termWs = null;
    setTermStatus('Disconnected (slot waits for NSH to exit)', false);
    $('term-connect').style.display = '';
    $('term-disc').style.display = 'none';
  };
  socket.onerror = function () {
    toast('Terminal unavailable: check origin or an existing NSH session', true);
  };
}
function disconnectTerminal() {
  termQueue = [];
  if (termWs) termWs.close();
}
function sendTerminalCmd(command) {
  showPage('terminal');
  if (command.length > 128) { toast('Command too long', true); return; }
  if (termWs && termWs.readyState === WebSocket.OPEN) {
    termWs.send(command);
  } else if (termQueue.length) {
    toast('A command is already waiting for the connection', true);
  } else {
    termQueue.push(command);
    connectTerminal();
  }
}
function runScript(name) {
  if (!/^[A-Za-z0-9_-][A-Za-z0-9._-]*\.nsh$/.test(name) || name.length > 63) {
    toast('Unsupported script filename', true);
    return;
  }
  sendTerminalCmd('sh "/home/operator/' + name + '"\r');
}
