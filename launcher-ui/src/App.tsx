import React, { useEffect, useState } from 'react';
import {
  Play,
  FileText,
  Settings,
  Info,
  Minus,
  Square,
  X,
  CheckCircle2,
  AlertTriangle,
  Download,
  FolderOpen,
  RefreshCw,
  ArrowRight,
  Monitor,
  Volume2,
  Shield,
  Cpu,
  Clock,
  Check,
} from 'lucide-react';
import bgGenerals from './assets/bg_generals.jpg';
import appIcon from './assets/app_icon.png';

interface DetectedGame {
  title: string;
  path: string;
  isZeroHour: boolean;
  hasCoop: boolean;
}

interface LauncherCfg {
  borderless: boolean;
  camDrag: boolean;
  briefings: boolean;
  targetFps: number;
  aiPreset: number;
}

interface LauncherState {
  version: string;
  gameDir: string;
  hasCoopInstalled: boolean;
  steamRunning: boolean;
  cfg: LauncherCfg;
  detected: DetectedGame[];
}

declare global {
  interface Window {
    chrome?: {
      webview?: {
        postMessage: (msg: unknown) => void;
        addEventListener: (ev: string, fn: (e: { data: unknown }) => void) => void;
        removeEventListener: (ev: string, fn: (e: { data: unknown }) => void) => void;
      };
    };
  }
}

function postNative(action: string, payload: Record<string, unknown> = {}) {
  try {
    window.chrome?.webview?.postMessage({ action, ...payload });
  } catch {
    // dev preview fallback
  }
}

type TopTab = 'play' | 'patches' | 'settings';
type GameTab = 'generals' | 'zerohour';

const CHANGELOG_ITEMS = [
  {
    version: 'v1.0.0',
    date: '12.12.2026',
    highlights: [
      'Полноценное нативное Co-op лобби внутри игры (кампания, миссии, сохранения, чат)',
      'Плавные 60 FPS с точной 1.0x скоростью и Direct3D 9 без вылетов при Alt+Tab',
      '5-осевой баланс ИИ врагов и авто-скейлинг под 2–4 игроков',
      'Поддержка Steam-приглашений и синхронная передача сохранений',
    ],
  },
];

const AI_PRESETS = [
  { id: 0, name: 'Классика (1.0x)', desc: 'Оригинальный баланс одиночной кампании' },
  { id: 1, name: 'Кооп-Баланс (1.35x)', desc: 'Рекомендуется для 2 игроков: быстрее волны и экономика ИИ' },
  { id: 2, name: 'Тяжело (1.65x)', desc: 'Серьёзный вызов для слаженного отряда из 2–3 игроков' },
  { id: 3, name: 'Хардкор (2.0x)', desc: 'Максимальное давление ИИ, усиленная броня и быстрое производство' },
];

function WingsIcon({ active }: { active: boolean }) {
  return (
    <svg width="34" height="28" viewBox="0 0 64 52" fill="none" className="transition-opacity">
      <path
        d="M32 6L35.2 15.5H45.2L37.1 21.4L40.2 31L32 25.1L23.8 31L26.9 21.4L18.8 15.5H28.8L32 6Z"
        fill={active ? '#E2E8F0' : '#64748B'}
      />
      <path
        d="M4 14L20 20L16 25L6 22L4 14ZM8 26L21 29L18 34L10 32L8 26ZM60 14L44 20L48 25L58 22L60 14ZM56 26L43 29L46 34L54 32L56 26Z"
        fill={active ? '#CBD5E1' : '#475569'}
      />
    </svg>
  );
}

function StarBadgeIcon({ active }: { active: boolean }) {
  return (
    <svg width="30" height="30" viewBox="0 0 48 48" fill="none">
      <circle
        cx="24"
        cy="24"
        r="19"
        stroke={active ? '#F4B942' : '#64748B'}
        strokeWidth="2.8"
      />
      <path
        d="M24 10L27.5 20H38L29.5 26.2L32.8 36.2L24 30L15.2 36.2L18.5 26.2L10 20H20.5L24 10Z"
        fill={active ? '#F4B942' : '#64748B'}
      />
    </svg>
  );
}

export default function App() {
  const [gameTab, setGameTab] = useState<GameTab>('generals');
  const [topTab, setTopTab] = useState<TopTab>('play');
  const [aboutOpen, setAboutOpen] = useState(false);

  const [state, setState] = useState<LauncherState>({
    version: 'v1.0.0',
    gameDir: '',
    hasCoopInstalled: true,
    steamRunning: true,
    cfg: {
      borderless: true,
      camDrag: true,
      briefings: true,
      targetFps: 60,
      aiPreset: 1,
    },
    detected: [],
  });

  const [updateText, setUpdateText] = useState('Загрузка обновления лаунчера');
  const [updatePct, setUpdatePct] = useState(0);
  const [busy, setBusy] = useState(false);
  const [toast, setToast] = useState<string | null>(null);

  useEffect(() => {
    const onMsg = (e: { data: unknown }) => {
      const msg = e.data as Record<string, unknown>;
      if (!msg || typeof msg !== 'object') return;
      if (msg.type === 'state') {
        setState({
          version: String(msg.version || 'v1.0.0'),
          gameDir: String(msg.gameDir || ''),
          hasCoopInstalled: Boolean(msg.hasCoopInstalled),
          steamRunning: Boolean(msg.steamRunning),
          cfg: (msg.cfg as LauncherCfg) || state.cfg,
          detected: (msg.detected as DetectedGame[]) || [],
        });
        setBusy(false);
        setUpdateText('Установлена актуальная версия');
        setUpdatePct(100);
      } else if (msg.type === 'status') {
        const txt = String(msg.text || '');
        const pct = Number(msg.pct ?? 0);
        setUpdateText(txt);
        setUpdatePct(pct);
        setBusy(pct > 0 && pct < 100);
      } else if (msg.type === 'toast') {
        setToast(String(msg.text || ''));
        setTimeout(() => setToast(null), 3200);
      }
    };
    window.chrome?.webview?.addEventListener('message', onMsg);
    postNative('init');
    return () => {
      window.chrome?.webview?.removeEventListener('message', onMsg);
    };
  }, []);

  const updateCfg = (patch: Partial<LauncherCfg>) => {
    const next = { ...state.cfg, ...patch };
    setState((prev) => ({ ...prev, cfg: next }));
    postNative('saveConfig', { cfg: next });
  };

  const handlePrimaryAction = () => {
    if (busy || gameTab === 'zerohour') return;
    if (!state.gameDir) {
      setTopTab('settings');
      postNative('browseFolder');
      return;
    }
    if (!state.hasCoopInstalled) {
      setBusy(true);
      postNative('installOrUpdate');
      return;
    }
    postNative('launch');
  };

  const isReady = Boolean(state.gameDir) && state.hasCoopInstalled;

  return (
    <div className="flex h-screen w-screen bg-[#0F141C] text-slate-100 overflow-hidden">
      {/* LEFT SIDEBAR */}
      <aside className="w-[84px] shrink-0 bg-[#131820] border-r border-white/[0.06] flex flex-col items-center justify-between py-3.5 z-20">
        <div className="flex flex-col items-center w-full gap-5">
          {/* Brand Logo */}
          <div
            onMouseDown={() => postNative('dragWindow')}
            className="w-11 h-11 rounded-lg flex items-center justify-center cursor-move"
            title="C&C Generals: Co-op Mod"
          >
            <img
              src={appIcon}
              alt="Logo"
              className="w-10 h-10 rounded-lg object-cover shadow-md shadow-black/40"
              draggable={false}
            />
          </div>

          {/* Game Switcher */}
          <div className="flex flex-col w-full gap-2 mt-2">
            <button
              onClick={() => setGameTab('generals')}
              className={`relative w-full py-3 flex flex-col items-center gap-1.5 transition-colors cursor-pointer ${
                gameTab === 'generals'
                  ? 'bg-white/[0.05] text-white'
                  : 'text-slate-500 hover:text-slate-300 hover:bg-white/[0.02]'
              }`}
            >
              {gameTab === 'generals' && (
                <span className="absolute left-0 top-1.5 bottom-1.5 w-[3px] rounded-r bg-[#F4B942]" />
              )}
              <WingsIcon active={gameTab === 'generals'} />
              <span className="text-[11px] font-medium tracking-wide">Generals</span>
            </button>

            <button
              onClick={() => setGameTab('zerohour')}
              className={`relative w-full py-3 flex flex-col items-center gap-1.5 transition-colors cursor-pointer ${
                gameTab === 'zerohour'
                  ? 'bg-white/[0.05] text-white'
                  : 'text-slate-500 hover:text-slate-300 hover:bg-white/[0.02]'
              }`}
            >
              {gameTab === 'zerohour' && (
                <span className="absolute left-0 top-1.5 bottom-1.5 w-[3px] rounded-r bg-[#F4B942]" />
              )}
              <StarBadgeIcon active={gameTab === 'zerohour'} />
              <span className="text-[11px] font-medium tracking-wide">Zero Hour</span>
            </button>
          </div>
        </div>

        {/* Bottom Sidebar Links */}
        <div className="flex flex-col w-full gap-1 px-1.5">
          <button
            onClick={() => setTopTab('settings')}
            className={`w-full py-2 px-1 rounded-md flex items-center justify-center gap-1.5 text-[11px] transition-colors cursor-pointer ${
              topTab === 'settings'
                ? 'text-[#F4B942] bg-white/[0.05]'
                : 'text-slate-400 hover:text-slate-200 hover:bg-white/[0.03]'
            }`}
          >
            <Settings className="w-3.5 h-3.5 shrink-0" />
            <span className="truncate">Настройки</span>
          </button>
          <button
            onClick={() => setAboutOpen(true)}
            className="w-full py-2 px-1 rounded-md flex items-center justify-center gap-1.5 text-[11px] text-slate-400 hover:text-slate-200 hover:bg-white/[0.03] transition-colors cursor-pointer"
          >
            <Info className="w-3.5 h-3.5 shrink-0" />
            <span className="truncate">О лаунчере</span>
          </button>
        </div>
      </aside>

      {/* MAIN AREA */}
      <div className="flex-1 flex flex-col min-w-0 relative">
        {/* TOP NAVIGATION & WINDOW BAR */}
        <header
          onMouseDown={(e) => {
            if ((e.target as HTMLElement).closest('button')) return;
            postNative('dragWindow');
          }}
          className="h-[54px] shrink-0 bg-[#11161F] border-b border-white/[0.06] flex items-center justify-between px-6 z-20"
        >
          <nav className="flex items-center gap-7 h-full">
            <button
              onClick={() => setTopTab('play')}
              className={`relative h-full flex items-center gap-2 text-[14px] font-medium transition-colors cursor-pointer ${
                topTab === 'play' ? 'text-white' : 'text-slate-400 hover:text-slate-200'
              }`}
            >
              <Play className="w-4 h-4 fill-current" />
              <span>Играть</span>
              {topTab === 'play' && (
                <span className="absolute bottom-0 left-0 right-0 h-[2px] bg-[#F4B942]" />
              )}
            </button>

            <button
              onClick={() => setTopTab('patches')}
              className={`relative h-full flex items-center gap-2 text-[14px] font-medium transition-colors cursor-pointer ${
                topTab === 'patches' ? 'text-white' : 'text-slate-400 hover:text-slate-200'
              }`}
            >
              <FileText className="w-4 h-4" />
              <span>Патчи</span>
              {topTab === 'patches' && (
                <span className="absolute bottom-0 left-0 right-0 h-[2px] bg-[#F4B942]" />
              )}
            </button>

            <button
              onClick={() => setTopTab('settings')}
              className={`relative h-full flex items-center gap-2 text-[14px] font-medium transition-colors cursor-pointer ${
                topTab === 'settings' ? 'text-white' : 'text-slate-400 hover:text-slate-200'
              }`}
            >
              <Settings className="w-4 h-4" />
              <span>Настройки</span>
              {topTab === 'settings' && (
                <span className="absolute bottom-0 left-0 right-0 h-[2px] bg-[#F4B942]" />
              )}
            </button>
          </nav>

          {/* Window Controls */}
          <div className="flex items-center gap-1">
            <button
              onClick={() => postNative('minimize')}
              className="w-9 h-8 rounded flex items-center justify-center text-slate-400 hover:text-white hover:bg-white/[0.07] transition-colors cursor-pointer"
              title="Свернуть"
            >
              <Minus className="w-4 h-4" />
            </button>
            <button
              onClick={() => postNative('maximize')}
              className="w-9 h-8 rounded flex items-center justify-center text-slate-400 hover:text-white hover:bg-white/[0.07] transition-colors cursor-pointer"
              title="Развернуть"
            >
              <Square className="w-3.5 h-3.5" />
            </button>
            <button
              onClick={() => postNative('close')}
              className="w-9 h-8 rounded flex items-center justify-center text-slate-400 hover:text-white hover:bg-red-500/80 transition-colors cursor-pointer"
              title="Закрыть"
            >
              <X className="w-4 h-4" />
            </button>
          </div>
        </header>

        {/* UPDATE PROGRESS SUB-BAR */}
        <div className="shrink-0 bg-[#0D1219] px-7 pt-2.5 pb-2 border-b border-white/[0.05] z-10">
          <div className="flex items-center justify-between text-[12px] text-slate-400 mb-1.5">
            <span>
              {updateText} &nbsp;•&nbsp; {updatePct}%
            </span>
            <span className="flex items-center gap-2">
              <span
                className={`inline-block w-2 h-2 rounded-full ${
                  state.steamRunning ? 'bg-emerald-400' : 'bg-amber-400'
                }`}
              />
              <span className={state.steamRunning ? 'text-slate-300' : 'text-amber-300'}>
                {state.steamRunning ? 'Steam запущен' : 'Steam не запущен'}
              </span>
            </span>
          </div>
          <div className="w-full h-[3px] bg-white/[0.08] rounded-full overflow-hidden">
            <div
              className="h-full bg-[#F4B942] transition-all duration-300"
              style={{ width: `${Math.max(0, Math.min(100, updatePct))}%` }}
            />
          </div>
        </div>

        {/* CONTENT VIEWPORT */}
        <main className="flex-1 relative overflow-hidden flex flex-col">
          {/* HERO PLAY TAB */}
          {topTab === 'play' && gameTab === 'generals' && (
            <div className="flex-1 relative flex flex-col justify-between p-7">
              {/* Background Key Art */}
              <div className="absolute inset-0 pointer-events-none">
                <img
                  src={bgGenerals}
                  alt=""
                  className="w-full h-full object-cover object-right opacity-85"
                  draggable={false}
                />
                <div
                  className="absolute inset-0"
                  style={{
                    background:
                      'linear-gradient(90deg, #0F141C 0%, rgba(15,20,28,0.92) 34%, rgba(15,20,28,0.45) 68%, rgba(15,20,28,0.25) 100%)',
                  }}
                />
                <div
                  className="absolute inset-0"
                  style={{
                    background:
                      'linear-gradient(180deg, rgba(15,20,28,0.35) 0%, rgba(15,20,28,0.0) 40%, rgba(15,20,28,0.92) 100%)',
                  }}
                />
              </div>

              {/* Left Column: Title + Changelog Card */}
              <div className="relative z-10 flex flex-col gap-5 max-w-[390px] mt-1">
                <div>
                  <div className="text-[12px] tracking-[0.22em] text-slate-300/90 font-semibold uppercase">
                    COMMAND &amp; CONQUER™
                  </div>
                  <h1 className="font-display text-[56px] leading-[0.95] font-extrabold text-white tracking-tight mt-0.5 drop-shadow-lg">
                    GENERALS
                  </h1>
                  <div className="font-display text-[28px] leading-tight font-bold text-[#F4B942] tracking-[0.06em] mt-0.5">
                    CO-OP MOD
                  </div>
                </div>

                {/* Changelog Card */}
                <div className="rounded-xl bg-[#111721]/82 backdrop-blur-md border border-white/[0.09] p-5 shadow-2xl">
                  <div className="text-[15px] font-semibold text-white mb-2.5">
                    Список изменений
                  </div>
                  <div className="flex items-center gap-2 text-[13px] mb-3">
                    <span className="font-bold text-[#F4B942]">{state.version}</span>
                    <span className="text-slate-500">•</span>
                    <span className="text-slate-400">{CHANGELOG_ITEMS[0].date}</span>
                  </div>
                  <ul className="space-y-1.5 text-[13px] text-slate-300 leading-snug">
                    {CHANGELOG_ITEMS[0].highlights.slice(0, 3).map((item, i) => (
                      <li key={i} className="flex items-start gap-2">
                        <span className="text-slate-500 mt-0.5">•</span>
                        <span>{item}</span>
                      </li>
                    ))}
                  </ul>
                  <button
                    onClick={() => setTopTab('patches')}
                    className="mt-4 inline-flex items-center gap-1.5 text-[13px] font-medium text-[#F4B942] hover:text-[#FFD06B] transition-colors cursor-pointer"
                  >
                    <span className="underline underline-offset-4">Полный changelog</span>
                    <ArrowRight className="w-3.5 h-3.5" />
                  </button>
                </div>
              </div>

              {/* Bottom Docked Launch Bar */}
              <div className="relative z-10 rounded-xl bg-[#121822]/90 backdrop-blur-md border border-white/[0.08] px-5 py-3 flex items-center justify-between gap-4 shadow-2xl">
                <div className="flex items-center gap-3 min-w-0">
                  {isReady ? (
                    <CheckCircle2 className="w-5 h-5 text-emerald-400 shrink-0" />
                  ) : (
                    <AlertTriangle className="w-5 h-5 text-amber-400 shrink-0" />
                  )}
                  <div className="min-w-0">
                    <div className="text-[14px] font-medium text-slate-100 truncate">
                      {!state.gameDir
                        ? 'Папка с игрой не выбрана'
                        : isReady
                        ? 'Готов к запуску'
                        : 'Требуется установка файлов мода'}
                    </div>
                    {state.gameDir && (
                      <div className="text-[11px] text-slate-400 truncate max-w-[460px]">
                        {state.gameDir}
                      </div>
                    )}
                  </div>
                </div>

                <button
                  onClick={handlePrimaryAction}
                  disabled={busy}
                  className="shrink-0 h-[44px] px-7 rounded-lg bg-[#F4B942] hover:bg-[#FFC757] active:scale-[0.99] disabled:opacity-60 text-[#12161E] font-bold text-[15px] inline-flex items-center gap-2.5 shadow-lg shadow-[#F4B942]/20 transition-all cursor-pointer"
                >
                  {isReady ? (
                    <>
                      <Play className="w-4 h-4 fill-current" />
                      <span>Запустить игру</span>
                    </>
                  ) : (
                    <>
                      <Download className="w-4 h-4" />
                      <span>{state.gameDir ? 'Установить мод' : 'Выбрать папку'}</span>
                    </>
                  )}
                </button>
              </div>
            </div>
          )}

          {/* ZERO HOUR COMING SOON */}
          {topTab === 'play' && gameTab === 'zerohour' && (
            <div className="flex-1 flex flex-col items-center justify-center p-10 text-center">
              <div className="w-16 h-16 rounded-2xl bg-white/[0.04] border border-white/[0.08] flex items-center justify-center mb-4">
                <Clock className="w-8 h-8 text-[#F4B942]" />
              </div>
              <h2 className="font-display text-3xl font-bold text-white">
                ZERO HOUR — CO-OP MOD
              </h2>
              <p className="text-slate-400 text-sm max-w-md mt-2">
                Поддержка кооперативной кампании для дополнения Zero Hour запланирована следующим этапом после финальной полировки оригинальных Generals.
              </p>
              <button
                onClick={() => setGameTab('generals')}
                className="mt-6 px-5 py-2.5 rounded-lg bg-white/[0.06] hover:bg-white/[0.1] text-sm font-medium text-white transition-colors cursor-pointer"
              >
                Вернуться к Generals
              </button>
            </div>
          )}

          {/* PATCHES TAB */}
          {topTab === 'patches' && (
            <div className="flex-1 overflow-y-auto p-7 space-y-5">
              <div className="flex items-center justify-between">
                <div>
                  <h2 className="font-display text-2xl font-bold text-white">Патчи и обновления</h2>
                  <p className="text-xs text-slate-400 mt-0.5">
                    История версий и проверка обновлений через GitHub Releases
                  </p>
                </div>
                <button
                  onClick={() => {
                    setBusy(true);
                    postNative('installOrUpdate');
                  }}
                  disabled={busy}
                  className="px-4 py-2 rounded-lg bg-[#F4B942] hover:bg-[#FFC757] text-[#12161E] font-semibold text-xs inline-flex items-center gap-2 transition-colors cursor-pointer disabled:opacity-50"
                >
                  <RefreshCw className={`w-3.5 h-3.5 ${busy ? 'animate-spin' : ''}`} />
                  <span>Проверить обновления</span>
                </button>
              </div>

              {CHANGELOG_ITEMS.map((rel) => (
                <div
                  key={rel.version}
                  className="rounded-xl bg-[#141A24] border border-white/[0.08] p-5"
                >
                  <div className="flex items-center gap-3 mb-3">
                    <span className="px-2.5 py-0.5 rounded bg-[#F4B942]/15 text-[#F4B942] text-xs font-bold">
                      {rel.version}
                    </span>
                    <span className="text-xs text-slate-400">{rel.date}</span>
                  </div>
                  <ul className="space-y-2 text-sm text-slate-300">
                    {rel.highlights.map((h, i) => (
                      <li key={i} className="flex items-start gap-2.5">
                        <Check className="w-4 h-4 text-emerald-400 shrink-0 mt-0.5" />
                        <span>{h}</span>
                      </li>
                    ))}
                  </ul>
                </div>
              ))}
            </div>
          )}

          {/* SETTINGS TAB */}
          {topTab === 'settings' && (
            <div className="flex-1 overflow-y-auto p-7 space-y-5">
              <div>
                <h2 className="font-display text-2xl font-bold text-white">Настройки и папки</h2>
                <p className="text-xs text-slate-400 mt-0.5">
                  Параметры сохраняются напрямую в coop_config.ini
                </p>
              </div>

              {/* Game Folder Selection */}
              <div className="rounded-xl bg-[#141A24] border border-white/[0.08] p-5 space-y-3">
                <div className="flex items-center justify-between">
                  <div className="flex items-center gap-2 text-sm font-semibold text-white">
                    <FolderOpen className="w-4 h-4 text-[#F4B942]" />
                    <span>Папка игры Command &amp; Conquer: Generals</span>
                  </div>
                  <div className="flex items-center gap-2">
                    <button
                      onClick={() => postNative('rescan')}
                      className="px-3 py-1.5 rounded-md bg-white/[0.06] hover:bg-white/[0.1] text-xs text-slate-200 inline-flex items-center gap-1.5 cursor-pointer"
                    >
                      <RefreshCw className="w-3.5 h-3.5" />
                      Автопоиск
                    </button>
                    <button
                      onClick={() => postNative('browseFolder')}
                      className="px-3 py-1.5 rounded-md bg-[#F4B942] hover:bg-[#FFC757] text-[#12161E] font-semibold text-xs cursor-pointer"
                    >
                      Выбрать папку...
                    </button>
                  </div>
                </div>

                <div className="px-3.5 py-2.5 rounded-lg bg-[#0D1219] border border-white/[0.06] text-xs text-slate-300 font-mono truncate">
                  {state.gameDir || 'Папка не выбрана'}
                </div>

                {state.detected.length > 0 && (
                  <div className="space-y-1.5 pt-1">
                    <div className="text-[11px] text-slate-400">Найденные установки на диске:</div>
                    {state.detected.map((d) => (
                      <button
                        key={d.path}
                        onClick={() => postNative('selectDir', { path: d.path })}
                        className={`w-full text-left px-3 py-2 rounded-lg border text-xs flex items-center justify-between transition-colors cursor-pointer ${
                          d.path.toLowerCase() === state.gameDir.toLowerCase()
                            ? 'bg-[#F4B942]/10 border-[#F4B942]/40 text-white'
                            : 'bg-white/[0.02] border-white/[0.06] text-slate-300 hover:bg-white/[0.05]'
                        }`}
                      >
                        <span className="truncate">{d.title} — {d.path}</span>
                        <span className="text-[11px] shrink-0 ml-2 text-emerald-400">
                          {d.hasCoop ? 'Мод установлен' : 'Оригинал'}
                        </span>
                      </button>
                    ))}
                  </div>
                )}
              </div>

              {/* Graphics & Gameplay Grid */}
              <div className="grid grid-cols-2 gap-4">
                <div className="rounded-xl bg-[#141A24] border border-white/[0.08] p-5 space-y-4">
                  <div className="flex items-center gap-2 text-sm font-semibold text-white">
                    <Monitor className="w-4 h-4 text-[#F4B942]" />
                    <span>Графика и окно</span>
                  </div>

                  <div className="flex items-center justify-between">
                    <div>
                      <div className="text-xs font-medium text-slate-200">Ограничение FPS</div>
                      <div className="text-[11px] text-slate-400">Логика игры всегда 1.0x</div>
                    </div>
                    <div className="flex gap-1">
                      {[30, 60, 120].map((fps) => (
                        <button
                          key={fps}
                          onClick={() => updateCfg({ targetFps: fps })}
                          className={`px-2.5 py-1 rounded text-xs font-semibold cursor-pointer ${
                            state.cfg.targetFps === fps
                              ? 'bg-[#F4B942] text-[#12161E]'
                              : 'bg-white/[0.06] text-slate-300 hover:bg-white/[0.1]'
                          }`}
                        >
                          {fps}
                        </button>
                      ))}
                    </div>
                  </div>

                  <label className="flex items-center justify-between cursor-pointer">
                    <div>
                      <div className="text-xs font-medium text-slate-200">Полноэкранный без рамки</div>
                      <div className="text-[11px] text-slate-400">Мгновенный Alt+Tab без вылетов</div>
                    </div>
                    <input
                      type="checkbox"
                      checked={state.cfg.borderless}
                      onChange={(e) => updateCfg({ borderless: e.target.checked })}
                      className="w-4 h-4 accent-[#F4B942]"
                    />
                  </label>

                  <label className="flex items-center justify-between cursor-pointer">
                    <div className="flex items-center gap-2">
                      <Volume2 className="w-3.5 h-3.5 text-slate-400" />
                      <div>
                        <div className="text-xs font-medium text-slate-200">Видео-брифинги (.bik)</div>
                        <div className="text-[11px] text-slate-400">Ролики перед миссиями</div>
                      </div>
                    </div>
                    <input
                      type="checkbox"
                      checked={state.cfg.briefings}
                      onChange={(e) => updateCfg({ briefings: e.target.checked })}
                      className="w-4 h-4 accent-[#F4B942]"
                    />
                  </label>
                </div>

                <div className="rounded-xl bg-[#141A24] border border-white/[0.08] p-5 space-y-3">
                  <div className="flex items-center gap-2 text-sm font-semibold text-white">
                    <Shield className="w-4 h-4 text-[#F4B942]" />
                    <span>Сложность ИИ по умолчанию</span>
                  </div>
                  <div className="space-y-1.5">
                    {AI_PRESETS.map((p) => (
                      <button
                        key={p.id}
                        onClick={() => updateCfg({ aiPreset: p.id })}
                        className={`w-full text-left px-3 py-2 rounded-lg border transition-colors cursor-pointer ${
                          state.cfg.aiPreset === p.id
                            ? 'bg-[#F4B942]/12 border-[#F4B942]/45 text-white'
                            : 'bg-white/[0.02] border-white/[0.06] text-slate-300 hover:bg-white/[0.05]'
                        }`}
                      >
                        <div className="text-xs font-semibold">{p.name}</div>
                        <div className="text-[11px] text-slate-400">{p.desc}</div>
                      </button>
                    ))}
                  </div>
                </div>
              </div>
            </div>
          )}

          {/* Toast */}
          {toast && (
            <div className="fixed bottom-20 right-7 z-40 px-4 py-2.5 rounded-lg bg-[#192231] border border-[#F4B942]/40 text-xs text-white shadow-xl">
              {toast}
            </div>
          )}
        </main>
      </div>

      {/* ABOUT MODAL */}
      {aboutOpen && (
        <div
          onClick={() => setAboutOpen(false)}
          className="fixed inset-0 z-50 bg-black/65 backdrop-blur-sm flex items-center justify-center p-6"
        >
          <div
            onClick={(e) => e.stopPropagation()}
            className="w-full max-w-md rounded-xl bg-[#141A24] border border-white/[0.1] p-6 shadow-2xl space-y-4"
          >
            <div className="flex items-center justify-between">
              <div className="flex items-center gap-3">
                <img src={appIcon} alt="" className="w-10 h-10 rounded-lg" />
                <div>
                  <div className="font-display font-bold text-lg text-white">
                    Generals Co-op Launcher
                  </div>
                  <div className="text-xs text-[#F4B942]">{state.version}</div>
                </div>
              </div>
              <button
                onClick={() => setAboutOpen(false)}
                className="p-1.5 rounded text-slate-400 hover:text-white hover:bg-white/[0.07] cursor-pointer"
              >
                <X className="w-4 h-4" />
              </button>
            </div>
            <p className="text-xs text-slate-300 leading-relaxed">
              Нативный кооперативный мод для Command &amp; Conquer: Generals (2–4 игрока, общая база Archon, все 22 миссии кампаний, 60 FPS / Direct3D 9, сетевой Steam-коннект и синхронные сохранения).
            </p>
            <div className="flex items-center gap-2 text-xs text-slate-400 pt-1">
              <Cpu className="w-4 h-4 text-[#F4B942]" />
              <span>Win32 + Edge WebView2 • React + Tailwind CSS</span>
            </div>
          </div>
        </div>
      )}
    </div>
  );
}
