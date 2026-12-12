// Shared interaction primitives: accessible modal, rule dialog, toast.
import { icon } from './icons.js';

let openModalCount = 0;

export function openModal({ title, description = '', body, submitLabel = 'Save', cancelLabel = 'Cancel', destructive = false, onSubmit }) {
  const previous = document.activeElement;
  const wrap = document.createElement('div');
  wrap.className = 'modal-layer';
  wrap.innerHTML = '<div class="modal-backdrop" data-modal-close></div>' +
    '<section class="modal" role="dialog" aria-modal="true" aria-labelledby="modal-title">' +
    '<header class="modal-head"><div><h2 id="modal-title"></h2><p class="modal-desc"></p></div><button class="icon-button" type="button" data-modal-close aria-label="Close dialog">' + icon('action.close', 20) + '</button></header>' +
    '<form class="modal-form" novalidate><div class="modal-body"></div><footer class="modal-foot"><button class="btn btn-quiet" type="button" data-modal-close></button><button class="btn ' + (destructive ? 'btn-danger' : 'btn-primary') + '" type="submit"></button></footer></form></section>';
  wrap.querySelector('h2').textContent = title;
  const desc = wrap.querySelector('.modal-desc');
  desc.textContent = description;
  desc.hidden = !description;
  wrap.querySelector('.modal-body').innerHTML = body || '';
  wrap.querySelector('.modal-foot [data-modal-close]').textContent = cancelLabel;
  wrap.querySelector('button[type="submit"]').textContent = submitLabel;
  document.body.appendChild(wrap);
  document.body.classList.add('modal-open');
  openModalCount += 1;

  const modal = wrap.querySelector('.modal');
  const form = wrap.querySelector('form');
  const focusables = () => [...modal.querySelectorAll('button, input, select, textarea, a[href], [tabindex]:not([tabindex="-1"])')].filter((node) => !node.disabled && node.offsetParent !== null);
  const close = () => {
    if (!wrap.isConnected) return;
    wrap.remove();
    openModalCount = Math.max(0, openModalCount - 1);
    if (!openModalCount) document.body.classList.remove('modal-open');
    document.removeEventListener('keydown', onKey);
    if (previous && previous.focus) previous.focus();
  };
  const onKey = (event) => {
    if (event.key === 'Escape') { event.preventDefault(); close(); }
    if (event.key !== 'Tab') return;
    const nodes = focusables();
    if (!nodes.length) return;
    const first = nodes[0], last = nodes[nodes.length - 1];
    if (event.shiftKey && document.activeElement === first) { event.preventDefault(); last.focus(); }
    else if (!event.shiftKey && document.activeElement === last) { event.preventDefault(); first.focus(); }
  };
  document.addEventListener('keydown', onKey);
  wrap.querySelectorAll('[data-modal-close]').forEach((button) => button.addEventListener('click', close));
  form.addEventListener('submit', async (event) => {
    event.preventDefault();
    const submit = form.querySelector('button[type="submit"]');
    submit.disabled = true;
    try {
      const result = onSubmit ? await onSubmit(new FormData(form), close) : undefined;
      if (result !== false) close();
    } catch (error) {
      const message = wrap.querySelector('.modal-error') || document.createElement('p');
      message.className = 'modal-error';
      message.textContent = error.message || 'Something went wrong.';
      wrap.querySelector('.modal-body').appendChild(message);
      submit.disabled = false;
    }
  });
  requestAnimationFrame(() => {
    const first = modal.querySelector('input, select, textarea') || modal.querySelector('button[type="submit"]') || modal.querySelector('button');
    if (first) first.focus();
  });
  return { element: wrap, close };
}

export function confirmModal({ title, description, confirmLabel = 'Confirm', destructive = true, onConfirm }) {
  return openModal({ title, description, submitLabel: confirmLabel, destructive, onSubmit: async () => { if (onConfirm) await onConfirm(); } });
}

export function openRuleDialog({ devices, groups, onCreated }) {
  const controlDevices = devices.filter((device) => device.online !== false);
  const deviceOptions = controlDevices.slice(0, 20).map((device) => '<option value="' + device.ieee + '">' + String(device.name || device.ieee).replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c])) + '</option>').join('');
  const groupOptions = [...new Set(groups.length ? groups : ['General', 'Lighting', 'Climate', 'Safety'])].map((group) => '<option>' + group + '</option>').join('');
  const body = '<div class="field"><label for="rule-name">Name</label><input id="rule-name" name="name" required maxlength="64" placeholder="Evening hallway light" autocomplete="off"></div>' +
    '<div class="field-row"><div class="field"><label for="rule-group">Group</label><select id="rule-group" name="group">' + groupOptions + '</select></div>' +
    '<div class="field"><label for="rule-trigger">When</label><select id="rule-trigger" name="trigger"><option value="motion">Motion is detected</option><option value="contact">A door opens</option><option value="time">At a time</option><option value="manual">I run it manually</option></select></div></div>' +
    '<div class="field" data-trigger-device><label for="rule-device">Device</label><select id="rule-device" name="device">' + deviceOptions + '</select></div>' +
    '<div class="field" data-trigger-time hidden><label for="rule-time">Time</label><input id="rule-time" name="time" type="time" value="19:00"></div>' +
    '<div class="field"><label for="rule-action">Then</label><select id="rule-action" name="action"><option value="on">Turn a device on</option><option value="off">Turn a device off</option><option value="brightness">Set brightness to 60%</option></select></div>' +
    '<div class="field" data-action-device><label for="rule-target">Target device</label><select id="rule-target" name="target">' + deviceOptions + '</select></div>' +
    '<p class="field-note">Rules are created explicitly and can be paused. This dialog writes to the development mock only.</p>';
  setTimeout(() => {
    const trigger = document.querySelector('#rule-trigger');
    if (!trigger) return;
    const sync = () => {
      const value = trigger.value;
      const deviceField = document.querySelector('[data-trigger-device]');
      const timeField = document.querySelector('[data-trigger-time]');
      if (deviceField) deviceField.hidden = value === 'time' || value === 'manual';
      if (timeField) timeField.hidden = value !== 'time';
    };
    trigger.addEventListener('change', sync);
    sync();
  });
  return openModal({
    title: 'New automation',
    description: 'A trigger and one action. You can add conditions and more actions after it exists.',
    body,
    submitLabel: 'Create rule',
    onSubmit: async (data) => {
      const name = String(data.get('name') || '').trim();
      if (!name) throw new Error('Give the rule a name.');
      const triggerKind = String(data.get('trigger'));
      const target = String(data.get('target'));
      const triggerDevice = String(data.get('device'));
      const triggers = triggerKind === 'time'
        ? [{ kind: 'time', at: String(data.get('time') || '19:00') }]
        : triggerKind === 'manual'
          ? [{ kind: 'manual' }]
          : [{ kind: 'device', ieee: triggerDevice, key: triggerKind === 'motion' ? 'occupancy' : 'contact', value: 'true' }];
      const action = String(data.get('action'));
      const command = action === 'brightness' ? 'state=ON,brightness=152' : 'state=' + (action === 'on' ? 'ON' : 'OFF');
      await fetch('/api/automations', {
        method: 'POST', credentials: 'same-origin',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ name, group: String(data.get('group') || 'General'), active: true, triggers, conditions: [], actions: [{ kind: 'command', ieee: target, command }] }),
      }).then(async (response) => { if (!response.ok) throw new Error((await response.text()) || 'Could not create the rule.'); });
      if (onCreated) await onCreated();
    },
  });
}

export function showToast(message, { tone = 'neutral', timeout = 2200 } = {}) {
  const node = document.createElement('div');
  node.className = 'toast toast-' + tone;
  node.setAttribute('role', 'status');
  node.textContent = message;
  document.body.appendChild(node);
  setTimeout(() => node.remove(), timeout);
}
