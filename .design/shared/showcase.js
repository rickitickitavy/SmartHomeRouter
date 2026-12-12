import { ensureSprite, icon } from './icons.js';
import { openModal, showToast } from './primitives.js';
ensureSprite();
document.querySelectorAll('[data-icon]').forEach((node) => { node.innerHTML = icon(node.dataset.icon, Number(node.dataset.size || 18)); });
document.querySelectorAll('[data-demo-dialog]').forEach((button) => {
  button.onclick = () => openModal({
    title: 'New automation',
    description: 'A trigger and one action. You can add conditions later.',
    body: '<div class="field"><label for="demo-name">Name</label><input id="demo-name" class="input" placeholder="Evening hallway light"></div><div class="field"><label for="demo-trigger">When</label><select id="demo-trigger" class="select"><option>Motion is detected</option><option>At 19:00</option></select></div><div class="field"><label for="demo-action">Then</label><select id="demo-action" class="select"><option>Turn on a light</option><option>Set brightness</option></select></div>',
    submitLabel: 'Create rule',
    onSubmit: () => showToast('Rule created in the mock'),
  });
});
document.querySelectorAll('[data-demo-menu]').forEach((button) => {
  button.onclick = (event) => {
    event.stopPropagation();
    document.querySelectorAll('.menu').forEach((menu) => menu.remove());
    const rect = button.getBoundingClientRect();
    const menu = document.createElement('div');
    menu.className = 'menu';
    menu.innerHTML = '<button type="button">' + icon('action.edit', 15) + 'Rename device</button><button type="button">' + icon('action.refresh', 15) + 'Reconnect</button><hr><button type="button">' + icon('action.delete', 15) + 'Remove device</button>';
    menu.style.left = Math.min(rect.left, window.innerWidth - 210) + 'px';
    menu.style.top = (rect.bottom + window.scrollY + 4) + 'px';
    document.body.appendChild(menu);
    setTimeout(() => document.addEventListener('click', () => menu.remove(), { once: true }));
  };
});
