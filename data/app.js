let ws;
function init() {
  ws = new WebSocket('ws://' + location.hostname + '/ws');
  ws.onopen = ()=>log('WS connected'), ws.onclose = ()=>log('WS closed');
  ws.onmessage = (evt)=> {
    try {
      const d = JSON.parse(evt.data);
      if (d.type === 'status' || d.s1 !== undefined) {
        document.getElementById('s1').innerText = d.s1;
        document.getElementById('s2').innerText = d.s2;
        document.getElementById('state').innerText = d.state;
        document.getElementById('servo').innerText = d.servoPos;
      } else if (d.type === 'config' || d.distThreshold1 !== undefined) {
        // fill form
        document.getElementById('d1').value = d.distThreshold1;
        document.getElementById('d2').value = d.distThreshold2;
        document.getElementById('dt').value = d.detectTime;
        document.getElementById('pt').value = d.passedTime;
        document.getElementById('tc').value = d.timeoutClose;
        document.getElementById('so').value = d.servoOpen;
        document.getElementById('sc').value = d.servoClose;
        document.getElementById('mode').value = d.mode;
        log('Config loaded from device');
      } else if (d.type === 'ack') {
        log('ACK: ' + d.status);
      }
    } catch(e) {
      log('WS raw: ' + evt.data);
    }
  };
}

function wsSend(msg) {
  if (ws && ws.readyState === WebSocket.OPEN) ws.send(msg);
  else log('WS not open');
}

function saveConfig() {
  const payload = {
    saveConfig: true,
    distThreshold1: parseInt(document.getElementById('d1').value || 60),
    distThreshold2: parseInt(document.getElementById('d2').value || 45),
    detectTime: parseInt(document.getElementById('dt').value || 3000),
    passedTime: parseInt(document.getElementById('pt').value || 1000),
    timeoutClose: parseInt(document.getElementById('tc').value || 15000),
    servoOpen: parseInt(document.getElementById('so').value || 180),
    servoClose: parseInt(document.getElementById('sc').value || 0),
    mode: document.getElementById('mode').value
  };
  if (ws && ws.readyState === WebSocket.OPEN) {
    ws.send(JSON.stringify(payload));
    log('Sent config over WS');
  } else {
    // fallback: POST to /save
    fetch('/save', {
      method:'POST',
      headers: {'Content-Type': 'application/json'},
      body: JSON.stringify(payload)
    }).then(r=>r.text()).then(t=>{ log('Saved via HTTP'); })
    .catch(e=>log('Save fail: '+e));
  }
}

function resetDefaults(){
  // quick client-side defaults
  document.getElementById('d1').value = 60;
  document.getElementById('d2').value = 45;
  document.getElementById('dt').value = 3000;
  document.getElementById('pt').value = 1000;
  document.getElementById('tc').value = 15000;
  document.getElementById('so').value = 180;
  document.getElementById('sc').value = 0;
  document.getElementById('mode').value = 'smooth';
  log('Form reset to defaults (client)');
}

function log(msg){
  const el = document.getElementById('log');
  el.textContent = new Date().toLocaleTimeString() + ' ' + msg + '\n' + el.textContent;
}

window.addEventListener('load', init);