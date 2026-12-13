// Shared data layer for the three design directions.
// One mock dataset, one set of helpers, three different interfaces.

export const params = new URLSearchParams(location.search);
export const scenario = params.get('__scenario') || 'default';

export async function api(path, options) {
  const response = await fetch(path, Object.assign({ cache: 'no-store' }, options || {}));
  if (!response.ok) throw new Error(path + ' → ' + response.status);
  return response.json();
}

export async function load() {
  const [me, status, devices, automations, consoles, cameras, scenes] = await Promise.all([
    api('/api/auth/me'),
    api('/api/status'),
    api('/api/devices'),
    api('/api/automations'),
    api('/api/consoles/mine').catch(() => []),
    api('/api/cameras').catch(() => []),
    api('/api/scenes').catch(() => []),
  ]);
  // The mock freezes the gateway clock; use it so "last seen" is deterministic.
  let now = Date.now() / 1000;
  if (status.routerDateTime) {
    const parsed = Date.parse(status.routerDateTime.replace(' ', 'T') + '+03:00');
    if (!Number.isNaN(parsed)) now = parsed / 1000;
  }
  return { me, status, devices, automations, consoles, cameras, scenes, now };
}

export function go(screen, extra) {
  const url = new URL(location.href);
  url.searchParams.set('screen', screen);
  if (extra) for (const [key, value] of Object.entries(extra)) url.searchParams.set(key, value);
  location.href = url.toString();
}

export function screen() {
  return params.get('screen') || 'home';
}

const ROOM_ORDER = ['living', 'kitchen', 'dining', 'hall', 'study', 'bedroom', 'kids', 'bath', 'laundry', 'garage', 'terrace'];

export function rooms(devices) {
  const map = new Map();
  for (const device of devices) {
    const id = device.roomId || 'other';
    if (!map.has(id)) {
      map.set(id, { id, name: device.room || title(id), devices: [], order: ROOM_ORDER.indexOf(id) });
    }
    map.get(id).devices.push(device);
  }
  return [...map.values()].sort((a, b) => (a.order < 0 ? 99 : a.order) - (b.order < 0 ? 99 : b.order));
}

export function title(text) {
  return String(text || '').replace(/(^|\s)\S/g, (c) => c.toUpperCase());
}

export function deviceTypeLabel(device) {
  const kind = deviceKind(device);
  return ({ light: 'Light', plug: 'Plug', sensor: 'Sensor', lock: 'Lock', cover: 'Cover', other: 'Device' })[kind] || 'Device';
}

export function deviceKind(device) {
  const model = String(device.model || '').toLowerCase();
  const state = device.state || {};
  if (/lock/.test(model)) return 'lock';
  if (/curtain|blind|shade|cover|driver/.test(model)) return 'cover';
  if (/leak|contact|motion|sensor|thermostat|weather|soil|co2|temperature/.test(model)) return 'sensor';
  if (/plug|socket|relay|charger|heater|switch/.test(model)) return 'plug';
  if ('brightness' in state || 'color_temp' in state) return 'light';
  if ('occupancy' in state || 'contact' in state || 'water_leak' in state || 'soil_moisture' in state) return 'sensor';
  if ('power' in state) return 'plug';
  return 'other';
}

export function deviceValue(device) {
  const state = device.state || {};
  if (device.online === false) return { label: 'Offline', tone: 'bad' };
  if (state.water_leak === true) return { label: 'Leak', tone: 'bad' };
  if (state.occupancy === true) return { label: 'Motion', tone: 'warn' };
  if (state.contact === true) return { label: 'Open', tone: 'warn' };
  if (typeof state.temperature === 'number') {
    return { label: state.temperature.toFixed(1) + '°', unit: 'C', tone: 'neutral' };
  }
  if (typeof state.humidity === 'number' && !('state' in state)) {
    return { label: String(Math.round(state.humidity)), unit: '%', tone: 'neutral' };
  }
  if (typeof state.co2 === 'number') return { label: String(state.co2), unit: 'ppm', tone: state.co2 > 1000 ? 'warn' : 'neutral' };
  if (typeof state.soil_moisture === 'number') return { label: String(state.soil_moisture), unit: '%', tone: 'neutral' };
  if (typeof state.occupied_heating_setpoint === 'number') {
    return { label: state.occupied_heating_setpoint.toFixed(1), unit: 'C', tone: 'neutral' };
  }
  if (state.state === 'LOCKED') return { label: 'Locked', tone: 'ok' };
  if (state.state === 'UNLOCKED') return { label: 'Unlocked', tone: 'warn' };
  if (typeof state.position === 'number' && deviceKind(device) === 'cover') {
    if (state.position >= 100) return { label: 'Open', tone: 'neutral' };
    if (state.position <= 0) return { label: 'Closed', tone: 'neutral' };
    return { label: state.position + '%', unit: 'open', tone: 'neutral' };
  }
  if (state.state === 'ON' || state.state === 'OPEN') {
    if (typeof state.brightness === 'number' && state.brightness > 0 && deviceKind(device) === 'light') {
      return { label: String(Math.round((state.brightness / 254) * 100)), unit: '%', tone: 'ok' };
    }
    if (typeof state.power === 'number' && state.power > 0) return { label: String(Math.round(state.power)), unit: 'W', tone: 'ok' };
    return { label: state.state === 'ON' ? 'On' : 'Open', tone: 'ok' };
  }
  if (state.state === 'OFF' || state.state === 'CLOSED') return { label: 'Off', tone: 'muted' };
  return { label: '—', tone: 'muted' };
}

export function isOn(device) {
  const state = device.state || {};
  return state.state === 'ON' || state.state === 'OPEN' || (typeof state.brightness === 'number' && state.brightness > 0);
}

export function batteryTone(device) {
  if (typeof device.battery !== 'number' || device.battery === null) return 'none';
  if (device.battery <= 20) return 'bad';
  if (device.battery <= 40) return 'warn';
  return 'ok';
}

export function signalTone(device) {
  if (device.transport === 'mqtt') return 'none';
  if (device.online === false) return 'bad';
  if (typeof device.rssi !== 'number') return 'none';
  if (device.rssi <= -85) return 'bad';
  if (device.rssi <= -72) return 'warn';
  return 'ok';
}

export function ago(unix, now) {
  if (!unix) return 'never';
  const seconds = Math.max(0, Math.round((now || Date.now() / 1000) - unix));
  if (seconds < 60) return seconds + 's ago';
  if (seconds < 3600) return Math.round(seconds / 60) + 'm ago';
  if (seconds < 86400) return Math.round(seconds / 3600) + 'h ago';
  return Math.round(seconds / 86400) + 'd ago';
}

export function clock(unix) {
  return new Date(unix * 1000).toLocaleTimeString('en-GB', { hour: '2-digit', minute: '2-digit' });
}

export function day(unix) {
  return new Date(unix * 1000).toLocaleDateString('en-GB', { day: '2-digit', month: 'short' });
}

export function statusTone(status) {
  if (!status) return 'muted';
  if (!status.slaveConnected) return 'bad';
  if (status.lowMemory) return 'warn';
  if (status.devicesOnline < status.totalDevices) return 'warn';
  return 'ok';
}

export function exceptions(data) {
  const rows = [];
  for (const device of data.devices) {
    if (device.online === false) {
      rows.push({ tone: 'bad', text: device.name + ' is unreachable', meta: 'last seen ' + ago(device.lastSeen, data.now) });
    } else if (typeof device.battery === 'number' && device.battery <= 20) {
      rows.push({ tone: 'warn', text: device.name + ' battery ' + device.battery + '%', meta: 'replace soon' });
    }
  }
  for (const rule of data.automations) {
    if (rule.active && !rule.lastRun) rows.push({ tone: 'warn', text: rule.name + ' has never run', meta: 'armed' });
  }
  return rows;
}

export async function command(ieee, text) {
  return api('/api/devices/command', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ ieee, command: text }),
  });
}

export async function toggleAutomation(name, active) {
  return api('/api/automations/active', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ name, active }),
  });
}

// ---------------------------------------------------------------- SVG icons
const ICONS = {
  home: '<path d="M3 10.5 10 4l7 6.5V17a1 1 0 0 1-1 1h-4v-5H8v5H4a1 1 0 0 1-1-1z"/>',
  grid: '<path d="M3 3h6v6H3zM11 3h6v6h-6zM3 11h6v6H3zM11 11h6v6h-6z"/>',
  bolt: '<path d="M11 2 4 11h5l-1 7 7-9h-5z"/>',
  sliders: '<path d="M4 6h10M4 10h6M4 14h8"/><circle cx="16" cy="6" r="2"/><circle cx="12" cy="10" r="2"/><circle cx="14" cy="14" r="2"/>',
  chip: '<rect x="5" y="5" width="10" height="10" rx="1"/><path d="M8 2v3M12 2v3M8 15v3M12 15v3M2 8h3M2 12h3M15 8h3M15 12h3"/>',
  lamp: '<path d="M10 2v3M5 8a5 5 0 0 1 10 0v1H5zM8 12h4v5H8zM6 19h8"/>',
  plug: '<path d="M7 2v5M13 2v5M5 7h10v3a5 5 0 0 1-5 5 5 5 0 0 1-5-5zM10 15v5"/>',
  sensor: '<circle cx="10" cy="10" r="2"/><path d="M6.5 6.5a5 5 0 0 0 0 7M13.5 6.5a5 5 0 0 1 0 7M3.5 3.5a9 9 0 0 0 0 13M16.5 3.5a9 9 0 0 1 0 13"/>',
  lock: '<rect x="4" y="9" width="12" height="8" rx="1"/><path d="M7 9V7a3 3 0 0 1 6 0v2"/>',
  blind: '<path d="M3 4h14M3 7h14M3 10h14M3 13h9M3 16h14"/>',
  camera: '<rect x="3" y="6" width="10" height="8" rx="1"/><path d="m13 9 4-2v6l-4-2z"/>',
  wifi: '<path d="M2.5 7a11 11 0 0 1 15 0M5 10a7 7 0 0 1 10 0M7.5 13a3 3 0 0 1 5 0"/><circle cx="10" cy="16" r="1"/>',
  alert: '<path d="M10 3 2.5 16h15zM10 8v4M10 14.5v.5"/>',
  battery: '<rect x="2" y="6" width="14" height="8" rx="1"/><path d="M16 9v2"/>',
  search: '<circle cx="9" cy="9" r="5"/><path d="m13 13 4 4"/>',
  clock: '<circle cx="10" cy="10" r="7"/><path d="M10 6v4l3 2"/>',
  arrow: '<path d="M4 10h11M11 6l4 4-4 4"/>',
  chevron: '<path d="m7 5 5 5-5 5"/>',
  check: '<path d="m4 10 4 4 8-9"/>',
  power: '<path d="M10 2v8M6 5a6 6 0 1 0 8 0"/>',
  mesh: '<circle cx="10" cy="10" r="2"/><circle cx="3" cy="5" r="1.6"/><circle cx="17" cy="5" r="1.6"/><circle cx="4" cy="16" r="1.6"/><circle cx="16" cy="16" r="1.6"/><path d="m4.2 6 4 3M15.8 6l-4 3M5 15l3.5-3M15 15l-3.5-3"/>',
  play: '<path d="M6 4l10 6-10 6z"/>',
  moon: '<path d="M15 12a6 6 0 0 1-7-7 6 6 0 1 0 7 7z"/>',
  sun: '<circle cx="10" cy="10" r="3.4"/><path d="M10 2v2M10 16v2M2 10h2M16 10h2M4.3 4.3l1.4 1.4M14.3 14.3l1.4 1.4M15.7 4.3l-1.4 1.4M5.7 14.3l-1.4 1.4"/>',
  rooms: '<path d="M3 9.5 10 4l7 5.5V17H3z"/><path d="M8 17v-5h4v5"/>',
  device: '<rect x="4" y="3" width="12" height="14" rx="2"/><path d="M7 7h6M7 10h4"/>',
  automation: '<path d="M4 6h7M4 10h5M4 14h7"/><path d="m13 5 2 2 3-3M13 13l2 2 3-3"/>',
  settings: '<circle cx="10" cy="10" r="2.4"/><path d="M10 2.5v2M10 15.5v2M2.5 10h2M15.5 10h2M4.7 4.7l1.4 1.4M13.9 13.9l1.4 1.4M15.3 4.7l-1.4 1.4M6.1 13.9l-1.4 1.4"/>',
  user: '<circle cx="10" cy="7" r="3"/><path d="M4 17a6 6 0 0 1 12 0"/>',
  plus: '<path d="M10 4v12M4 10h12"/>',
  close: '<path d="m5 5 10 10M15 5 5 15"/>',
  more: '<circle cx="4" cy="10" r="1"/><circle cx="10" cy="10" r="1"/><circle cx="16" cy="10" r="1"/>',
  spark: '<path d="M10 2v4M10 14v4M2 10h4M14 10h4M4.5 4.5l2.8 2.8M12.7 12.7l2.8 2.8M15.5 4.5l-2.8 2.8M7.3 12.7l-2.8 2.8"/>',
  thermometer: '<path d="M8 3a2 2 0 0 1 4 0v8.5a4 4 0 1 1-4 0z"/><path d="M10 7v6"/>',
  droplet: '<path d="M10 2s5 5.2 5 9a5 5 0 0 1-10 0c0-3.8 5-9 5-9z"/>',
  shield: '<path d="M10 2 3.5 5v5c0 4 3 6.5 6.5 8 3.5-1.5 6.5-4 6.5-8V5z"/>',
  door: '<path d="M5 17V3h9v14M5 17h11M8 10h.01"/>',
  speaker: '<rect x="5" y="3" width="10" height="14" rx="3"/><circle cx="10" cy="12" r="2"/>',
  energy: '<path d="M11 2 4 11h5l-1 7 7-9h-5z"/>',
  history: '<path d="M3 10a7 7 0 1 0 2-5M3 4v4h4"/><path d="M10 6v4l3 2"/>',
  filter: '<path d="M3 5h14M6 10h8M8 15h4"/>',
  wifi: '<path d="M2.5 7a11 11 0 0 1 15 0M5 10a7 7 0 0 1 10 0M7.5 13a3 3 0 0 1 5 0"/><circle cx="10" cy="16" r="1"/>',
  chevronDown: '<path d="m5 7 5 5 5-5"/>',
  chevronLeft: '<path d="m12 5-5 5 5 5"/>',
};

export function icon(name, size) {
  const body = ICONS[name] || ICONS.grid;
  return '<svg class="ico" viewBox="0 0 20 20" width="' + (size || 18) + '" height="' + (size || 18) +
    '" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">' + body + '</svg>';
}

export function iconForDevice(device) {
  const kind = deviceKind(device);
  return icon({ light: 'lamp', plug: 'plug', sensor: 'sensor', lock: 'lock', cover: 'blind' }[kind] || 'chip');
}

function sentenceDevice(byIeee, ieee) {
  const device = byIeee.get(ieee);
  return device ? device.name : 'the device';
}

function triggerSentence(trigger, byIeee) {
  if (!trigger || !trigger.kind) return 'you ask';
  if (trigger.kind === 'time') return 'it is ' + (trigger.at || 'the scheduled time');
  if (trigger.kind === 'sun') {
    const offset = Number(trigger.offsetMin) || 0;
    const event = title(trigger.event || 'sun');
    if (!offset) return 'it is ' + event.toLowerCase();
    return event.toLowerCase() + (offset > 0 ? ' plus ' : ' minus ') + Math.abs(offset) + ' minutes';
  }
  if (trigger.kind === 'device') {
    const name = sentenceDevice(byIeee, trigger.ieee);
    const key = String(trigger.key || 'state');
    const value = String(trigger.value == null ? '' : trigger.value);
    if (key === 'occupancy') return value === 'true' ? ('motion is detected in ' + (byIeee.get(trigger.ieee)?.room || name)) : ('motion clears in ' + (byIeee.get(trigger.ieee)?.room || name));
    if (key === 'contact') return value === 'true' ? name + ' opens' : name + ' closes';
    if (key === 'water_leak') return value === 'true' ? name + ' detects water' : name + ' is dry';
    if (key === 'state') return name + (value.toUpperCase() === 'ON' ? ' turns on' : ' turns off');
    if (key === 'temperature') return name + ' reaches ' + value + '°';
    if (key === 'humidity') return name + ' reaches ' + value + '%';
    if (key === 'co2') return name + ' reaches ' + value + ' ppm';
    return name + ' ' + key.replace(/_/g, ' ') + (value ? ' is ' + value : ' changes');
  }
  if (trigger.kind === 'manual') return 'you run it';
  return 'the trigger fires';
}

function actionSentence(action, byIeee) {
  if (!action || !action.kind) return 'do nothing';
  if (action.kind === 'email') return 'email ' + (action.to || 'the owner');
  if (action.kind === 'http') return 'call ' + (action.method || 'GET') + ' ' + (action.url || 'an endpoint');
  if (action.kind !== 'command') return action.kind;
  const name = sentenceDevice(byIeee, action.ieee);
  const command = String(action.command || '');
  const parts = command.split(',').map((part) => part.trim());
  const said = [];
  parts.forEach((part) => {
    const [rawKey, rawValue] = part.split('=');
    const key = (rawKey || '').trim();
    const value = (rawValue || '').trim();
    if (key === 'state') said.push((value.toUpperCase() === 'ON' ? 'turn on ' : 'turn off ') + name);
    else if (key === 'brightness') said.push('set ' + name + ' to ' + Math.round(Number(value) / 254 * 100) + '% brightness');
    else if (key === 'position') said.push((Number(value) >= 100 ? 'open ' : Number(value) <= 0 ? 'close ' : 'move ') + name);
    else if (key === 'color_temp') said.push('set ' + name + ' warmth');
    else said.push('set ' + name + ' ' + key.replace(/_/g, ' ') + (value ? ' to ' + value : ''));
  });
  return said.join(' and ') || 'send a command';
}

export function ruleSentence(rule, devices) {
  const trigger = (rule.triggers || [])[0] || {};
  const action = (rule.actions || [])[0] || {};
  const byIeee = new Map((devices || []).map((device) => [device.ieee, device]));
  return {
    when: triggerSentence(trigger, byIeee),
    then: actionSentence(action, byIeee),
    conditions: (rule.conditions || []).length,
    actions: (rule.actions || []).length,
  };
}

export function escapeHtml(text) {
  return String(text == null ? '' : text).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
}

export function toast(root, text) {
  const node = document.createElement('div');
  node.className = 'proto-toast';
  node.textContent = text;
  root.appendChild(node);
  setTimeout(() => node.remove(), 1800);
}
