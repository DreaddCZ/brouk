/** Settings page rules kept free of the DOM. */
import type { SettingItem } from './api.js';
import { onWindows } from '../shared/platform.js';

export interface Section {
  readonly title: string;
  readonly items: readonly SettingItem[];
}

/** Items grouped by their section, in the order the sections first appear. */
export function sections(items: readonly SettingItem[]): Section[] {
  const result: { title: string; items: SettingItem[] }[] = [];
  for (const item of items) {
    let section = result.find((s) => s.title === item.section);
    if (section === undefined) {
      section = { title: item.section, items: [] };
      result.push(section);
    }
    section.items.push(item);
  }
  return result;
}

/**
 * A topic in the settings sidebar: the settings for all profiles and those
 * set per profile (shown with a tab per profile) on one page.
 */
export interface Topic {
  readonly title: string;
  readonly global: readonly SettingItem[];
  readonly profile: readonly SettingItem[];
}

/** Profile sections shown under a global topic of another name. */
const kTopicOfSection: Readonly<Record<string, string>> = { Profile: 'Profiles' };

/** The sidebar topic a section of settings belongs to. */
export function topicOfSection(section: string): string {
  return kTopicOfSection[section] ?? section;
}

/**
 * The topics, in the order of the global sections, then topics only a
 * profile has. Hidden items (see isShown) are left out.
 */
export function topics(global: readonly SettingItem[], profile: readonly SettingItem[]): Topic[] {
  const result: { title: string; global: SettingItem[]; profile: SettingItem[] }[] = [];
  const topicFor = (section: string): { global: SettingItem[]; profile: SettingItem[] } => {
    const title = topicOfSection(section);
    let topic = result.find((t) => t.title === title);
    if (topic === undefined) {
      topic = { title, global: [], profile: [] };
      result.push(topic);
    }
    return topic;
  };
  for (const item of global) {
    if (isShown(item, global)) topicFor(item.section).global.push(item);
  }
  for (const item of profile) {
    if (isShown(item, profile)) topicFor(item.section).profile.push(item);
  }
  return result;
}

/**
 * The proxy modes (017) each network setting matters for; settings of other
 * modes are hidden, as Firefox greys them out.
 */
const kProxyModesOfSetting: Readonly<Record<string, readonly string[]>> = {
  'network.proxy.http': ['manual'],
  'network.proxy.http_tls': ['manual'],
  'network.proxy.use_http_for_https': ['manual'],
  'network.proxy.https': ['manual'],
  'network.proxy.socks': ['manual'],
  'network.proxy.pac_url': ['pac'],
  'network.proxy.bypass': ['manual', 'ssh'],
  'network.proxy.ssh_host': ['ssh'],
  'network.proxy.ssh_port': ['ssh'],
  'network.proxy.ssh_options': ['ssh'],
  'network.proxy.ssh_stop': ['ssh'],
  'network.proxy.ssh_idle_minutes': ['ssh'],
  'network.webrtc_proxy_only': ['manual', 'pac', 'ssh'],
};

/**
 * Whether an item is shown: the custom search address only matters when
 * "Custom" is the search engine, and proxy settings only for their proxy
 * mode.
 */
export function isShown(item: SettingItem, all: readonly SettingItem[]): boolean {
  if (item.key === 'search.custom_template') {
    const engine = all.find((i) => i.key === 'search.engine');
    return engine?.value === 'custom' || item.value !== '';
  }
  const modes = kProxyModesOfSetting[item.key];
  if (modes !== undefined) {
    const mode = all.find((i) => i.key === 'network.proxy.mode')?.value;
    if (typeof mode !== 'string' || !modes.includes(mode)) return false;
    if (item.key === 'network.proxy.https') {
      // Hidden while the HTTP proxy is used for HTTPS too.
      return all.find((i) => i.key === 'network.proxy.use_http_for_https')?.value === false;
    }
    if (item.key === 'network.proxy.ssh_idle_minutes') {
      return all.find((i) => i.key === 'network.proxy.ssh_stop')?.value === 'idle';
    }
  }
  return true;
}

/** The parts of a keydown event a shortcut is recorded from. */
export interface KeyPress {
  readonly key: string;
  readonly code: string;
  readonly metaKey: boolean;
  readonly ctrlKey: boolean;
  readonly altKey: boolean;
  readonly shiftKey: boolean;
}

const kNamedKeys: Readonly<Record<string, string>> = {
  ArrowLeft: 'left',
  ArrowRight: 'right',
  ArrowUp: 'up',
  ArrowDown: 'down',
  Tab: 'tab',
  ' ': 'space',
  Enter: 'return',
  Escape: 'escape',
  Home: 'home',
  End: 'end',
  PageUp: 'pageup',
  PageDown: 'pagedown',
  ',': 'comma',
  '+': 'plus',
};

/** With Option, macOS types special characters: the US key is used instead. */
const kCodeKeys: Readonly<Record<string, string>> = {
  Minus: '-',
  Equal: '=',
  BracketLeft: '[',
  BracketRight: ']',
  Backslash: '\\',
  Semicolon: ';',
  Quote: "'",
  Comma: ',',
  Period: '.',
  Slash: '/',
  Backquote: '`',
};

/**
 * The shortcut a key press records, written as the settings file has it
 * ("ctrl+opt+shift+cmd+t" on macOS, "ctrl+alt+shift+t" on Windows), or null
 * if it is not a shortcut (or only a modifier key): such keys edit the
 * text. A shortcut needs Cmd or Ctrl on macOS and Ctrl or Alt on Windows,
 * except F1 to F12 (and Esc on Windows). Letters keep Shift; other
 * characters are recorded as typed ("cmd+}" for Cmd+Shift+]), as the browser
 * matches them, except digits on Windows, which it matches by key.
 */
export function shortcutFromKey(press: KeyPress, windows = onWindows()): string | null {
  const functionKey = /^F([1-9]|1[0-2])$/.exec(press.key);
  let key: string | undefined;
  let shift = press.shiftKey;
  if (functionKey !== null) {
    key = press.key.toLowerCase();
  } else if (press.key === 'Backspace' || press.key === 'Delete') {
    // "delete" is ⌫ on macOS and Del on Windows, as the keys are named there.
    if (press.key === (windows ? 'Delete' : 'Backspace')) key = 'delete';
  } else if (windows && /^Digit[0-9]$/.test(press.code)) {
    key = press.code.slice(5);
  } else if (kNamedKeys[press.key] !== undefined) {
    key = kNamedKeys[press.key];
    if (key === 'comma' || key === 'plus') shift = false;
  } else if (/^Key[A-Z]$/.test(press.code)) {
    key = press.code.slice(3).toLowerCase();
  } else if (/^Digit[0-9]$/.test(press.code) && (press.altKey || !press.shiftKey)) {
    key = press.code.slice(5);
  } else if (press.altKey && kCodeKeys[press.code] !== undefined) {
    key = kCodeKeys[press.code];
  } else if (press.key.length === 1 && press.key > ' ' && press.key <= '~') {
    key = press.key;
    shift = false;  // Already in the character ("}" for Shift+]).
  }
  if (key === undefined) return null;
  if (windows) {
    // The Windows key belongs to the system.
    if (press.metaKey) return null;
    if (functionKey === null && key !== 'escape' && !press.ctrlKey && !press.altKey) return null;
  } else if (functionKey === null && !press.metaKey && !press.ctrlKey) {
    return null;
  }
  const parts: string[] = [];
  if (press.ctrlKey) parts.push('ctrl');
  if (press.altKey) parts.push(windows ? 'alt' : 'opt');
  if (shift) parts.push('shift');
  if (press.metaKey) parts.push('cmd');
  parts.push(key);
  return parts.join('+');
}

/** A setting to show: its key, and the profile id for a profile's setting. */
export interface SettingTarget {
  readonly profile: string | null;
  readonly key: string;
}

/** Reads "#global:search.engine" or "#<profile id>:profile.color". */
export function parseSettingTarget(hash: string): SettingTarget | null {
  const match = /^#([a-z0-9-]+):([a-z0-9_.]+)$/.exec(hash);
  if (match === null) return null;
  const [, scope = '', key = ''] = match;
  return { profile: scope === 'global' ? null : scope, key };
}

/** What a settings search found in one topic. */
export interface SearchHit {
  readonly title: string;
  /** The topic itself matches, by its title or by what its panels hold. */
  readonly topicMatches: boolean;
  readonly global: readonly SettingItem[];
  readonly profile: readonly SettingItem[];
}

/**
 * Words for what some topics show besides settings (lists, buttons), so a
 * search finds the topic.
 */
const kTopicKeywords: Readonly<Record<string, string>> = {
  'Ad blocking': 'filter lists my filters update',
  Autofill: 'saved entries contact address company',
  Links: 'rules routing wrappers',
  'Site permissions': 'camera microphone location notifications allowed blocked',
  'Settings files': 'export import folder yaml',
  History: 'clear browsing data',
  Advanced: 'log',
};

/** Lower case without accents, so "Uber" finds "über" and back. */
function fold(text: string): string {
  return text.normalize('NFD').replace(/\p{M}/gu, '').toLowerCase();
}

/**
 * The settings matching `query`, topic by topic in sidebar order: every word
 * of the query must appear in the setting's label, description, choices,
 * section or topic. `extraTitles` are topics without settings of their own.
 */
export function searchSettings(
  query: string,
  all: readonly Topic[],
  extraTitles: readonly string[],
): SearchHit[] {
  const words = fold(query).split(/\s+/).filter((w) => w !== '');
  if (words.length === 0) return [];
  const matches = (text: string): boolean => {
    const folded = fold(text);
    return words.every((w) => folded.includes(w));
  };
  const itemText = (topic: string, item: SettingItem): string =>
    [topic, item.section, item.label, item.description, ...item.choices.map((c) => c.label)].join(' ');
  const hits: SearchHit[] = [];
  const titles = [...all.map((t) => t.title), ...extraTitles.filter((t) => !all.some((a) => a.title === t))];
  for (const title of titles) {
    const topic = all.find((t) => t.title === title);
    const topicMatches = matches(`${title} ${kTopicKeywords[title] ?? ''}`);
    const global = (topic?.global ?? []).filter((i) => matches(itemText(title, i)));
    const profile = (topic?.profile ?? []).filter((i) => matches(itemText(title, i)));
    if (topicMatches || global.length > 0 || profile.length > 0) {
      hits.push({ title, topicMatches, global, profile });
    }
  }
  return hits;
}
