// Semantic device/room mapping shared by every concept. Screens ask for a
// semantic key, never a library icon name.

const ROOM_MAP = {
  living: 'room.living', kitchen: 'room.kitchen', dining: 'room.dining',
  bedroom: 'room.bedroom', kids: 'room.bedroom', bath: 'room.bath',
  bathroom: 'room.bath', study: 'room.study', hall: 'room.hall',
  hallway: 'room.hall', laundry: 'room.hall', garage: 'room.garage',
  terrace: 'room.outdoor', garden: 'room.outdoor', outside: 'room.outdoor',
};

export function roomIconKey(roomId, roomName = '') {
  if (ROOM_MAP[String(roomId || '').toLowerCase()]) return ROOM_MAP[String(roomId).toLowerCase()];
  const name = String(roomName || '').toLowerCase();
  if (/kitchen/.test(name)) return 'room.kitchen';
  if (/bed/.test(name)) return 'room.bedroom';
  if (/bath|toilet|wc/.test(name)) return 'room.bath';
  if (/study|office|desk/.test(name)) return 'room.study';
  if (/garage/.test(name)) return 'room.garage';
  if (/terrace|garden|outdoor|yard/.test(name)) return 'room.outdoor';
  if (/living|lounge/.test(name)) return 'room.living';
  if (/dining/.test(name)) return 'room.dining';
  return 'room.hall';
}

export function deviceIconKey(device) {
  if (!device) return 'device.light';
  const model = String(device.model || '').toLowerCase();
  const name = String(device.name || '').toLowerCase();
  const state = device.state || {};
  const haystack = model + ' ' + name;

  if (/camera|doorbell/.test(haystack)) return 'device.camera';
  if (/lock/.test(haystack) || 'LOCKED' === state.state || 'UNLOCKED' === state.state) return 'device.lock';
  if ('water_leak' in state || /leak/.test(haystack)) return 'device.leak';
  if ('occupancy' in state || /motion|pir/.test(haystack)) return 'device.motion';
  if ('contact' in state) return 'device.contact';
  if ('position' in state) return /blind|shade|roller/.test(haystack) ? 'device.blind' : 'device.curtain';
  if ('occupied_heating_setpoint' in state || /thermostat|trv|radiator|valve/.test(haystack)) return /trv|radiator|valve/.test(haystack) ? 'device.trv' : 'device.thermostat';
  if ('co2' in state || /co2|air quality|voc/.test(haystack)) return 'device.air';
  if ('illuminance' in state && !('brightness' in state)) return 'device.illuminance';
  if ('temperature' in state && 'humidity' in state) return 'device.temperature';
  if ('humidity' in state && !('brightness' in state)) return 'device.humidity';
  if ('temperature' in state) return 'device.temperature';
  if (/speaker|audio|sonos/.test(haystack)) return 'device.speaker';
  if (/repeater/.test(haystack)) return 'device.repeater';
  if (/gateway|hub/.test(haystack)) return 'device.gateway';
  if (/strip|backlight/.test(haystack)) return 'device.strip';
  if (/pendant/.test(haystack)) return 'device.pendant';
  if (/lamp|bulb/.test(haystack)) return /desk|floor|table/.test(haystack) ? 'device.lamp' : 'device.light';
  if (/socket/.test(haystack)) return 'device.socket';
  if (/plug|outlet/.test(haystack)) return 'device.plug';
  if (/switch|button|remote/.test(haystack)) return 'device.switch';
  return 'device.light';
}

export function batteryKey(level) {
  if (typeof level !== 'number') return 'battery.full';
  if (level <= 5) return 'battery.empty';
  if (level <= 20) return 'battery.low';
  if (level <= 50) return 'battery.medium';
  if (level <= 80) return 'battery.high';
  return 'battery.full';
}

export function signalKey(rssi) {
  if (typeof rssi !== 'number') return 'signal.none';
  if (rssi >= -55) return 'signal.full';
  if (rssi >= -67) return 'signal.high';
  if (rssi >= -75) return 'signal.medium';
  if (rssi >= -85) return 'signal.low';
  return 'signal.none';
}

export function signalLabel(rssi) {
  if (typeof rssi !== 'number') return 'No radio signal';
  if (rssi >= -55) return 'Excellent signal';
  if (rssi >= -67) return 'Good signal';
  if (rssi >= -75) return 'Fair signal';
  if (rssi >= -85) return 'Weak signal';
  return 'Very weak signal';
}

export function stateKey(device) {
  if (!device || device.online === false) return 'state.offline';
  const state = device.state || {};
  if (state.water_leak === true) return 'state.error';
  if (typeof device.battery === 'number' && device.battery <= 15) return 'state.warning';
  if (typeof device.rssi === 'number' && device.rssi <= -85) return 'state.warning';
  return 'state.ok';
}

export function stateLabel(device) {
  if (!device) return 'Unknown';
  if (device.online === false) return 'Offline';
  if ((device.state || {}).water_leak === true) return 'Leak detected';
  if (typeof device.battery === 'number' && device.battery <= 15) return 'Battery low';
  if (typeof device.rssi === 'number' && device.rssi <= -85) return 'Weak signal';
  return 'Online';
}
