/* SPDX-License-Identifier: GPL-3.0-or-later
 * The link between FlyByWire's flyPad and the aircraft plugin: the native tablet frame (read), the native
 * action strings (write), touches of the cockpit screen, and "did the picture change" for the texture capture.
 * The page has no network; everything comes from and goes to the plugin (docs/EFB_DEVELOPMENT.md). */

export type Frame = any;

type Listener = () => void;
type Message = { type: string; [key: string]: unknown };

const host = (window as any).webkit?.messageHandlers?.a380 as { postMessage(m: Message): void } | undefined;

let frame: Frame | null = (window as any).__a380First ?? null;   /* template.html starts the page with it */
let started = false;
let valid = false;
let dirty = true;
let nextId = frame?.ack ?? 0;
const sent: string[] = [];
const frameListeners = new Set<Listener>();

export const getFrame = (): Frame | null => frame;
export const isLive = (): boolean => valid;
export const tabletIndex = /tablet=1/.test(window.location.search) ? 1 : 0;

/** Calls back after every new native frame. */
export const onFrame = (listener: Listener): (() => void) => {
  frameListeners.add(listener);
  return () => frameListeners.delete(listener);
};

/* Actions wait in a queue: the plugin drains at most 32 per frame, and a dragged slider or a filled cabin
 * writes far more. A newer value for the same thing replaces one that still waits. */
type Queued = { action: string; key: string; sent?: (id: number) => void };
const queue: Queued[] = [];
const PER_TICK = 10;

/* A private code is never kept or printed */
const shown = (action: string): string => (action.startsWith('acars code') ? 'acars code' : action);

/** Sends one action to the plugin, which checks every value again ("<verb> [args]", docs/EFB_DEVELOPMENT.md).
 *  `key`: replaces a waiting action with the same key; `onSent` learns the action's id (frame.ack >= id: done). */
export const post = (action: string, key = '', onSent?: (id: number) => void): void => {
  if (action.length > 115 || !/^[\x20-\x7e]+$/.test(action)) {
    console.warn(`flyPad: action not sent (${shown(action).slice(0, 40)})`);
    return;
  }
  const waiting = key ? queue.find((q) => q.key === key) : undefined;
  if (waiting) {
    waiting.action = action;
    waiting.sent = onSent;
  } else queue.push({ action, key, sent: onSent });
};

const flush = (): void => {
  for (let n = 0; n < PER_TICK && queue.length; n += 1) {
    const { action, sent: onSent } = queue.shift()!;
    nextId += 1;
    sent.push(`${nextId} ${shown(action)}`);
    if (sent.length > 64) sent.shift();
    host?.postMessage({ type: 'a380x-efb-action', id: nextId, action });
    onSent?.(nextId);
  }
};

/* Told by FlyByWire's flyPad itself (patches/shell.mjs): whether it shows its pages. The plugin needs it for the one
 * power button of both tablets. */
let shows = false;
export const screenOn = (): boolean => shows;
export const reportScreen = (on: boolean): void => {
  shows = on;
  post(`fp screen ${on ? 1 : 0}`, 'screen');
};

export const markDirty = (): void => {
  dirty = true;
};

/* ---- Touch: the cockpit screen's down / move / up become the mouse events a browser would send ----------
 * The simulator's browser (Coherent GT) knows mouse events only, and FlyByWire's flyPad and its libraries are
 * written for that: no pointer events, no touch events (globals.ts hides window.PointerEvent for the same reason:
 * the on-screen keyboard would otherwise wait for pointer events and lose the input's focus on every key). */
const touch = {
  epoch: undefined as number | undefined,
  lastSeq: 0,
  down: null as Element | null,
  path: [] as Element[],               /* the pressed element and its ancestors, as they were when it was pressed */
  reveal: false,                       /* this press made hidden content visible: it does not click yet */
  over: null as Element | null,
  scroller: null as Element | null,
  scrolled: false,
  x: 0, y: 0, startX: 0, startY: 0, scrollX: 0, scrollY: 0,
  mouse: false,                        /* the plugin told where the mouse is (frame.touch.hover) */
  lastClick: null as Element | null,
  lastClickAt: 0,
};
const MOVE_SLOP = 14;
const WHEEL_PX = 60;

const fire = (target: Element, type: string, x: number, y: number, buttons: number, related: Element | null = null): boolean => {
  const init = {
    bubbles: true, cancelable: true, composed: true, view: window, clientX: x, clientY: y, screenX: x, screenY: y,
    button: 0, buttons, detail: type === 'click' ? 1 : type === 'dblclick' ? 2 : 0, relatedTarget: related,
  };
  return target.dispatchEvent(new MouseEvent(type, init));
};

/* :hover, :focus and :active follow the computer's own mouse and window, which this page never sees. build.mjs writes
 * them as attributes in the style sheet, and these functions set the attributes ([data-xh], [data-xf], [data-xw] for
 * :focus-within, [data-xa]) - only on elements a style asks for, so that nothing else counts as a change. */
const stateful = new Map<string, string>();
const styled = (attribute: string): string => {
  const known = stateful.get(attribute);
  if (known !== undefined) return known;
  const found = new Set<string>();
  const pattern = new RegExp(`((?:\\\\.|[^\\s,>+~])*)\\[${attribute}\\]`, 'g');
  const read = (rules: CSSRuleList): void => {
    for (const rule of Array.from(rules)) {
      if (rule instanceof CSSStyleRule) for (const m of rule.selectorText.matchAll(pattern)) found.add(m[1] || '*');
      else if ('cssRules' in rule) read((rule as CSSGroupingRule).cssRules);
    }
  };
  for (const sheet of Array.from(document.styleSheets)) read(sheet.cssRules);
  const selector = [...found].map((s) => s.replace(/\[data-x\w\]/g, '')).join(',');
  stateful.set(attribute, selector);
  return selector;
};
const marked: Record<string, Element[]> = {};
const mark = (attribute: string, target: Element | null, ancestors = true): void => {
  const selector = styled(attribute);
  const next: Element[] = [];
  for (let e = target; e && selector; e = ancestors ? e.parentElement : null) if (e.matches(selector)) next.push(e);
  (marked[attribute] ?? []).forEach((e) => { if (!next.includes(e)) e.removeAttribute(attribute); });
  next.forEach((e) => { if (!e.hasAttribute(attribute)) e.setAttribute(attribute, ''); });
  marked[attribute] = next;
};

const hover = (target: Element | null, x: number, y: number, buttons: number): void => {
  const from = touch.over;
  if (from !== target) {
    touch.over = target;
    if (from) fire(from, 'mouseout', x, y, buttons, target);
    if (target) fire(target, 'mouseover', x, y, buttons, from);
  }
  mark('data-xh', target);
};

/* Dragging a list scrolls it; dragging a slider, a chart or an input does not. */
const scrollerOf = (target: Element | null): Element | null => {
  for (let e = target; e && e !== document.body; e = e.parentElement) {
    if (e.matches('input, canvas, .rc-slider, .grabbable, .hg-theme-default, .react-transform-wrapper')) return null;
    const style = getComputedStyle(e);
    if (/(auto|scroll)/.test(style.overflowY) && e.scrollHeight > e.clientHeight + 2) return e;
    if (/(auto|scroll)/.test(style.overflowX) && e.scrollWidth > e.clientWidth + 2) return e;
  }
  return null;
};

/* Some buttons show only while the pointer is over their card (opacity 0 until :hover). A mouse hovers before it
 * clicks; a finger or a VR controller touches at once, so its first touch only shows them. */
const hidden = (target: Element | null): Element | null => {
  for (let e = target; e && e !== document.body; e = e.parentElement) if (getComputedStyle(e).opacity === '0') return e;
  return null;
};
const appeared = (e: Element): boolean =>
  getComputedStyle(e).opacity !== '0' || e.getAnimations().some((a) => 'transitionProperty' in a && (a as CSSTransition).transitionProperty === 'opacity');

/* What a click at the release point belongs to. Like a browser: the nearest element that holds both the press and
 * the release. An element that was drawn again in between counts when it looks the same; something else that came
 * to light (the page behind a menu that closed) is not clicked. */
const looksLike = (a: Element, b: Element): boolean => a.tagName === b.tagName && a.getAttribute('class') === b.getAttribute('class');
const clickTarget = (pressed: Element, released: Element, near: boolean): Element | null => {
  if (pressed === released) return pressed;
  if (near) {
    if (pressed.isConnected) return pressed;
    if (looksLike(pressed, released)) return released;
  }
  return touch.path.find((e) => e.isConnected && e.contains(released)) ?? null;
};

/* X-Plane keeps the computer's keyboard focus, so the Windows helper's windows never have it. Chromium then moves
 * document.activeElement without a word to the page: no field would open the on-screen keyboard or take keys. So the
 * page sends the focus events itself whenever the browser did not. */
const browser = { focus: HTMLElement.prototype.focus, blur: HTMLElement.prototype.blur };
let focusHeard = 0;
const hear = (e: Event): void => { if (e.isTrusted) focusHeard += 1; };
document.addEventListener('focusin', hear, true);
document.addEventListener('focusout', hear, true);
const focused = (): Element | null => (document.activeElement === document.body ? null : document.activeElement);
const moveFocus = (move: () => void): void => {
  const from = focused();
  const heard = focusHeard;
  move();
  const to = focused();
  if (from === to || focusHeard !== heard) return;
  const tell = (target: Element | null, other: Element | null, type: string, bubbles: boolean): void => {
    target?.dispatchEvent(new FocusEvent(type, { bubbles, composed: true, view: window, relatedTarget: other }));
  };
  tell(from, to, 'blur', false);
  tell(from, to, 'focusout', true);
  if (focused() !== to) return;   /* a listener moved it on, and that was told already */
  tell(to, from, 'focus', false);
  tell(to, from, 'focusin', true);
};
HTMLElement.prototype.focus = function focus(this: HTMLElement, options?: FocusOptions): void { moveFocus(() => browser.focus.call(this, options)); };
HTMLElement.prototype.blur = function blur(this: HTMLElement): void { moveFocus(() => browser.blur.call(this)); };

const focusable = (target: Element | null): HTMLElement | null =>
  (target?.closest('input, textarea, select, button, [tabindex], a[href]') as HTMLElement | null) ?? null;

const point = (type: number, x: number, y: number): void => {
  const target = document.elementFromPoint(x, y);
  dirty = true;
  if (type === 1) {
    touch.down = target;
    touch.path = [];
    for (let e = target; e; e = e.parentElement) touch.path.push(e);
    touch.scroller = scrollerOf(target);
    touch.scrolled = false;
    touch.startX = x; touch.startY = y;
    touch.scrollX = touch.scroller?.scrollLeft ?? 0;
    touch.scrollY = touch.scroller?.scrollTop ?? 0;
    const unseen = hidden(target);
    hover(target, x, y, 1);
    touch.reveal = unseen !== null && appeared(unseen);
    mark('data-xa', target);
    if (!target) return;
    fire(target, 'mousemove', x, y, 0);
    const allowed = fire(target, 'mousedown', x, y, 1);
    /* the browser's own default of a mouse press: focus moves */
    const next = focusable(target);
    const active = document.activeElement as HTMLElement | null;
    if (allowed) {
      if (next) { if (next !== active) next.focus(); } else if (active && active !== document.body) active.blur();
    }
  } else if (type === 0) {
    if (touch.scroller && (touch.scrolled || Math.hypot(x - touch.startX, y - touch.startY) > MOVE_SLOP)) {
      touch.scrolled = true;
      touch.scroller.scrollTop = touch.scrollY - (y - touch.startY);
      touch.scroller.scrollLeft = touch.scrollX - (x - touch.startX);
      return;
    }
    hover(target, x, y, 1);
    const moveTarget = target ?? touch.down;
    if (moveTarget) fire(moveTarget, 'mousemove', x, y, 1);
  } else {
    const up = target ?? touch.down;
    /* what was pressed learns of the release even outside it (a map would otherwise go on following the pointer) */
    if (touch.down && up !== touch.down && touch.down.isConnected && !touch.down.contains(up)) fire(touch.down, 'mouseup', x, y, 0);
    if (up) fire(up, 'mouseup', x, y, 0);
    if (type === 2 && !touch.scrolled && !touch.reveal && touch.down && target) {
      const clicked = clickTarget(touch.down, target, Math.hypot(x - touch.startX, y - touch.startY) < 24);
      if (clicked && clicked !== document.documentElement) {
        const now = Date.now();
        fire(clicked, 'click', x, y, 0);
        if (touch.lastClick === clicked && now - touch.lastClickAt < 450 && clicked.isConnected) {
          fire(clicked, 'dblclick', x, y, 0);
          touch.lastClick = null;
        } else {
          touch.lastClick = clicked;
          touch.lastClickAt = now;
        }
      }
    }
    touch.down = null;
    touch.scroller = null;
    mark('data-xa', null);
    hover(document.elementFromPoint(x, y), x, y, 0);   /* the pointer stays where it was released */
  }
  touch.x = x; touch.y = y;
};

/* The mouse without a press, every frame: what lies under it may change although it stands still. */
const pointer = (at: [number, number] | undefined): void => {
  if (touch.down) return;
  if (!at) {
    if (touch.mouse) hover(null, touch.x, touch.y, 0);
    touch.mouse = false;
    return;
  }
  const [x, y] = at;
  const moved = !touch.mouse || x !== touch.x || y !== touch.y;
  const target = document.elementFromPoint(x, y);
  touch.mouse = true; touch.x = x; touch.y = y;
  hover(target, x, y, 0);
  if (moved && target) fire(target, 'mousemove', x, y, 0);
};

const wheel = (x: number, y: number, clicks: number): void => {
  const target = document.elementFromPoint(x, y);
  if (!target) return;
  const deltaY = -clicks * WHEEL_PX;
  const init = { bubbles: true, cancelable: true, composed: true, view: window, clientX: x, clientY: y, deltaY, deltaMode: 0 };
  if (!target.dispatchEvent(new WheelEvent('wheel', init))) return;   /* the page used it, e.g. to zoom a chart */
  for (let e: Element | null = target; e && e !== document.body; e = e.parentElement) {
    const room = deltaY < 0 ? e.scrollTop > 0 : e.scrollTop + e.clientHeight < e.scrollHeight - 1;
    if (room && /(auto|scroll)/.test(getComputedStyle(e).overflowY)) { e.scrollTop += deltaY; return; }
  }
};

/* ---- Keys typed on the computer's keyboard while a text field is active (the plugin sends them then) -------- */
const KEYS: Record<number, [string, number]> = {
  8: ['Backspace', 8], 13: ['Enter', 13], 27: ['Escape', 27], 127: ['Delete', 46], 1: ['ArrowLeft', 37], 2: ['ArrowRight', 39], 3: ['Home', 36], 4: ['End', 35],
};
type Field = HTMLInputElement | HTMLTextAreaElement;
const isField = (e: unknown): e is Field => e instanceof HTMLTextAreaElement || (e instanceof HTMLInputElement && !/^(button|checkbox|radio|range|submit)$/.test(e.type));
/* Tells the plugin whether a field wants the keys. Asked every frame: a field that disappears with its page while it
 * has the focus says nothing, and the pilot's keys would go on ending up here. */
let typing = false;
const tellTyping = (): void => {
  const now = isField(document.activeElement);
  if (now === typing) return;
  typing = now;
  post(`fp typing ${now ? 1 : 0}`, 'typing');
};
const key = (code: number): void => {
  const field = document.activeElement;
  if (!isField(field)) return;
  const [name, keyCode] = KEYS[code] ?? [String.fromCharCode(code), String.fromCharCode(code).toUpperCase().charCodeAt(0)];
  const printable = code >= 32 && code < 127;
  const send = (type: string, number: number): boolean => {
    const event = new KeyboardEvent(type, { key: name, bubbles: true, cancelable: true, composed: true, view: window });
    for (const property of ['keyCode', 'which']) Object.defineProperty(event, property, { value: number });   /* FlyByWire reads keyCode */
    return field.dispatchEvent(event);
  };
  if (send('keydown', keyCode) && (!(printable || code === 13) || send('keypress', printable ? code : 13))) {
    const text = field.value;
    let from = field.selectionStart ?? text.length;
    let to = field.selectionEnd ?? text.length;
    let insert = '';
    let edit = true;
    if (printable) insert = name;
    else if (code === 8) { if (from === to) from = Math.max(0, from - 1); } else if (code === 127) { if (from === to) to = Math.min(text.length, to + 1); } else {
      edit = false;
      if (code === 27) field.blur();
      const caret = code === 1 ? Math.max(0, from - 1) : code === 2 ? Math.min(text.length, to + 1) : code === 3 ? 0 : code === 4 ? text.length : -1;
      if (caret >= 0) field.setSelectionRange(caret, caret);
    }
    if (edit && (insert || from !== to)) {
      const next = text.slice(0, from) + insert + text.slice(to);
      Object.getOwnPropertyDescriptor(Object.getPrototypeOf(field), 'value')!.set!.call(field, next);   /* React watches the field's own setter */
      field.setSelectionRange(from + insert.length, from + insert.length);
      field.dispatchEvent(new InputEvent('input', { bubbles: true, data: insert || null, inputType: insert ? 'insertText' : 'deleteContentBackward' }));
    }
  }
  send('keyup', keyCode);
  dirty = true;
};

const touches = (f: Frame): void => {
  const t = f.touch ?? { serial: 0, events: [] };
  if (touch.epoch !== f.epoch || t.serial < touch.lastSeq) {   /* first frame or plugin reload: skip history */
    touch.epoch = f.epoch;
    touch.lastSeq = t.serial;
    typing = false;   /* a plugin that started again does not know */
    return;
  }
  for (const [seq, type, x, y, n] of t.events) {
    if (seq > touch.lastSeq) {
      touch.lastSeq = seq;
      if (type === 5) wheel(x, y, n); else if (type === 6) key(n); else point(type, x, y);
    }
  }
  pointer(t.hover);
};

/* ---- Change detection: DOM changes, running transitions, scrolling ------------------------------------- */
let observer: MutationObserver | null = null;
let animating = false;
let animatedUntil = 0;       /* an SVG <animate> (the fuel tanks) changes the picture without changing the page */
let lastCapture = 0;
const KEEP_FRESH_MS = 3000;   /* catches what no observer reports (an input's value, a decoded picture) */

const changed = (records: MutationRecord[]): void => {
  if (records.length) dirty = true;
  const animated = (n: Node): boolean => n instanceof SVGElement && (n.tagName === 'animate' || n.querySelector('animate') !== null);
  if (records.some((r) => animated(r.target) || Array.from(r.addedNodes).some(animated))) animatedUntil = Date.now() + 1500;
};

export const watchPage = (): void => {
  observer = new MutationObserver(changed);
  observer.observe(document.documentElement, { attributes: true, childList: true, characterData: true, subtree: true });
  window.addEventListener('scroll', markDirty, true);
  window.addEventListener('input', markDirty, true);
  window.addEventListener('load', markDirty, true);
  /* A text stays invisible until its font is there, and a font is only fetched when a text first needs it: fetch all of
   * them now, while the tablet is still dark, and take a new picture when one has arrived. */
  const fonts = (document as any).fonts;
  fonts?.addEventListener?.('loadingdone', markDirty);
  fonts?.forEach?.((face: any) => { face.load().then(markDirty, () => undefined); });
  const focus = (e: Event): void => {
    const target = e.type === 'focusin' ? (e.target as Element) : null;
    mark('data-xf', target, false);
    mark('data-xw', target);
    tellTyping();
    dirty = true;
  };
  document.addEventListener('focusin', focus);
  document.addEventListener('focusout', focus);
};

/** An H: event of the simulator, e.g. the tablet's power button. */
export const interaction = (name: string): void => {
  document.getElementById('MSFS_REACT_MOUNT')?.parentElement?.dispatchEvent(new CustomEvent(name));
};

const update = (): void => interaction('update');

const consume = (): boolean => {
  tellTyping();
  flush();
  if (observer) changed(observer.takeRecords());
  const running = (document as any).getAnimations?.().some((a: Animation) => a.playState === 'running') ?? false;
  if (running || animating) dirty = true;
  animating = running;
  const now = Date.now();
  if (now < animatedUntil || now - lastCapture > KEEP_FRESH_MS) dirty = true;
  if (dirty) lastCapture = now;
  const result = dirty;
  dirty = false;
  return result;
};

/* ---- Entry points of the display helper (a380x_xpkit_host): true = take a new picture ------------------- */
const apply = (next: Frame, inputValid: boolean): boolean => {
  if (next && typeof next === 'object' && next.fp) {
    const first = !started;
    started = true;
    frame = next;
    valid = inputValid !== false;
    if (next.ack > nextId) nextId = next.ack;
    if (first) { touch.epoch = next.epoch; touch.lastSeq = next.touch?.serial ?? 0; }
    frameListeners.forEach((listener) => listener());
    if (!first) touches(next);
    update();
  }
  return consume();
};
const idle = (): boolean => {
  if (frame) update();
  return consume();
};

(window as any).__a380Efb = { apply, idle };
(window as any).__a380EfbCore = { sent, point, pointer, wheel, key, frame: getFrame, post };   /* tests and previews */

export const reportError = (text: string): void => host?.postMessage({ type: 'a380x-error', text: String(text).slice(0, 400) });
