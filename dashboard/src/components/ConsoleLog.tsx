import { Fragment } from 'preact';
import { useRef, useEffect, useState, useCallback, useMemo } from 'preact/hooks';
import Box from '@mui/material/Box';
import Skeleton from '@mui/material/Skeleton';
import Typography from '@mui/material/Typography';
import Chip from '@mui/material/Chip';
import Tooltip from '@mui/material/Tooltip';
import IconButton from '@mui/material/IconButton';
import InputBase from '@mui/material/InputBase';
import type { ConsoleCommand, LogEntry } from '../types/hooks';
import type { ConsoleLogProps } from '../types/components';
import * as sx from '../theme/styles';
import { colors } from '../theme/theme';

// ─── Configuration ────────────────────────────────────────────────────────────

/** Longest command line the firmware takes (commands::LINE_MAX_CHARS). */
const COMMAND_MAX_CHARS = 80;

/** Sent commands kept for the up and down arrow keys. */
const COMMAND_HISTORY_MAX = 50;

/** localStorage key for the autocomplete switch; '0' means off. */
const AUTOCOMPLETE_KEY = 'console-autocomplete';

/** Most suggestions listed at once. */
const SUGGESTIONS_MAX = 8;

/** A sent command stops showing as pending after this long with no new log line. */
const PENDING_TIMEOUT_MS = 10_000;

/** Sent commands, oldest first. Kept here so they outlast a change of view. */
const sentCommands: string[] = [];

// ─── Helpers ──────────────────────────────────────────────────────────────────

function readAutocomplete(): boolean {
  try {
    return window.localStorage.getItem(AUTOCOMPLETE_KEY) !== '0';
  } catch {
    return true;  // storage blocked: default on
  }
}

/** Commands whose name starts with what is typed; none once a name is complete. */
function matchCommands(commands: ConsoleCommand[], typed: string): ConsoleCommand[] {
  const prefix = typed.trimStart().toLowerCase();
  if (prefix === '') return [];
  return commands
    .filter((item) => item.name.startsWith(prefix) && item.name !== prefix.trimEnd())
    .slice(0, SUGGESTIONS_MAX);
}

function formatTime(entry: LogEntry): string {
  if (entry.epoch > 0) {
    const d  = new Date(entry.epoch * 1000);
    const hh = String(d.getHours()).padStart(2, '0');
    const mm = String(d.getMinutes()).padStart(2, '0');
    const ss = String(d.getSeconds()).padStart(2, '0');
    return `${hh}:${mm}:${ss}`;
  }
  const s  = Math.floor(entry.ms / 1000);
  const hh = String(Math.floor(s / 3600)).padStart(2, '0');
  const mm = String(Math.floor((s % 3600) / 60)).padStart(2, '0');
  const ss = String(s % 60).padStart(2, '0');
  return `T+${hh}:${mm}:${ss}`;
}

function lineColor(text: string): string {
  const t = text.toLowerCase();
  // Checked first: the echoed command may itself hold a word like "fault".
  if (t.includes('[commands] received >')) return colors.terminal.command;
  if (t.includes('[err]') || t.includes('failed') || t.includes(' error') || t.includes('fault') || t.includes('halting') || t.includes('power lost')) {
    return colors.terminal.error;
  }
  if (t.includes('warn') || t.includes('timeout') || t.includes('retry') || t.includes('power good: no')) {
    return colors.terminal.warn;
  }
  if (
    t.includes('complete') || t.includes('success') ||
    t.includes('initialized') || t.includes('initialisation complete') ||
    t.includes('connected') || t.includes('started') ||
    t.includes('setup complete') || t.includes('power restored') || t.includes('power good: yes')
  ) {
    return colors.terminal.ok;
  }
  return colors.terminal.text;
}

/**
 * A key per entry, shared by the lines one command logged; undefined for the
 * rest. Command numbers restart when the board reboots, which shows as its
 * uptime going backwards.
 */
function blockKeys(entries: LogEntry[]): (string | undefined)[] {
  let boot = 0;
  return entries.map((entry, index) => {
    if (index > 0 && entry.ms < entries[index - 1].ms) boot += 1;
    return entry.cmd === 0 ? undefined : `${boot}:${entry.cmd}`;
  });
}

// ─── Component ────────────────────────────────────────────────────────────────

export function ConsoleLog({ entries, onClear, fill = false, loading, onSend, connected, commands }: ConsoleLogProps) {
  const scrollRef          = useRef<HTMLDivElement>(null);
  const [autoScroll, setAutoScroll] = useState(true);
  const [command, setCommand] = useState('');
  /** Position in sentCommands while browsing with the arrows; its length when not. */
  const sentIndexRef = useRef(sentCommands.length);
  const inputRef     = useRef<HTMLInputElement>(null);
  /** Suggestion Tab will complete; reset whenever the text changes. */
  const [selected, setSelected] = useState(0);

  /** Commands sent but not yet answered in the log, oldest first. */
  const [pending, setPending] = useState<string[]>([]);
  /** Newest log entry when the oldest pending command was sent. */
  const lastEntryRef = useRef<LogEntry | undefined>(undefined);

  const blocks = useMemo(() => blockKeys(entries), [entries]);
  /** Command block picked out by a click; the other lines are dimmed. */
  const [pickedBlock, setPickedBlock] = useState<string>();
  const picked = pickedBlock !== undefined && blocks.includes(pickedBlock) ? pickedBlock : undefined;

  const pickBlock = useCallback((block: string) => {
    // A drag that selected text is not a click on the line.
    if (window.getSelection()?.isCollapsed === false) return;
    setPickedBlock((current) => (current === block ? undefined : block));
  }, []);

  useEffect(() => {
    if (picked === undefined) return undefined;
    const handleKey = (ev: KeyboardEvent) => {
      if (ev.key === 'Escape') setPickedBlock(undefined);
    };
    document.addEventListener('keydown', handleKey);
    return () => document.removeEventListener('keydown', handleKey);
  }, [picked]);

  const [autocomplete, setAutocomplete] = useState(readAutocomplete);
  /** Set by Escape; typing again brings the list back. */
  const [dismissed, setDismissed] = useState(false);

  const suggestions = useMemo(
    () => (autocomplete && !dismissed ? matchCommands(commands, command) : []),
    [autocomplete, dismissed, commands, command],
  );

  // A press anywhere outside the open list hides it, like Escape.
  const listRef = useRef<HTMLDivElement>(null);
  const listOpen = suggestions.length > 0;
  useEffect(() => {
    if (!listOpen) return undefined;
    const handlePress = (ev: MouseEvent) => {
      if (listRef.current?.contains(ev.target as Node)) return;
      setDismissed(true);
    };
    document.addEventListener('mousedown', handlePress);
    return () => document.removeEventListener('mousedown', handlePress);
  }, [listOpen]);

  const editCommand = useCallback((text: string) => {
    setCommand(text);
    setSelected(0);
    setDismissed(false);
  }, []);

  const toggleAutocomplete = useCallback(() => {
    setAutocomplete((on) => {
      try {
        window.localStorage.setItem(AUTOCOMPLETE_KEY, on ? '0' : '1');
      } catch {
        // Storage blocked: the choice lasts until the page reloads.
      }
      return !on;
    });
  }, []);

  /** Fill in a suggestion, ready for its arguments. */
  const complete = useCallback((item: ConsoleCommand) => {
    editCommand(`${item.name} `);
    inputRef.current?.focus();
  }, [editCommand]);

  const submit = useCallback(() => {
    const line = command.trim();
    if (line === '' || !onSend(line)) return;
    if (sentCommands[sentCommands.length - 1] !== line) sentCommands.push(line);
    if (sentCommands.length > COMMAND_HISTORY_MAX) sentCommands.shift();
    sentIndexRef.current = sentCommands.length;
    if (pending.length === 0) lastEntryRef.current = entries[entries.length - 1];
    setPending([...pending, line]);
    editCommand('');
    setAutoScroll(true);
  }, [command, onSend, editCommand, entries, pending]);

  // The board doesn't echo the command, so the first new log line counts as its
  // answer. A dropped link or a long silence clears the pending lines too.
  useEffect(() => {
    if (pending.length === 0) return undefined;
    if (!connected || entries[entries.length - 1] !== lastEntryRef.current) {
      setPending([]);
      return undefined;
    }
    const timer = setTimeout(() => setPending([]), PENDING_TIMEOUT_MS);
    return () => clearTimeout(timer);
  }, [pending, entries, connected]);

  const handleKeyDown = useCallback((ev: KeyboardEvent) => {
    if (ev.key === 'Enter') {
      ev.preventDefault();
      submit();
      return;
    }
    if (ev.key === 'Escape' && suggestions.length > 0) {
      ev.preventDefault();
      setDismissed(true);
      return;
    }
    if (ev.key === 'Tab' && suggestions.length > 0) {
      ev.preventDefault();
      complete(suggestions[Math.min(selected, suggestions.length - 1)]);
      return;
    }
    if (ev.key !== 'ArrowUp' && ev.key !== 'ArrowDown') return;
    ev.preventDefault();
    const step = ev.key === 'ArrowUp' ? -1 : 1;
    // With suggestions showing the arrows pick one; otherwise they recall sent lines.
    if (suggestions.length > 0) {
      setSelected((index) => (index + step + suggestions.length) % suggestions.length);
      return;
    }
    const next = Math.min(Math.max(sentIndexRef.current + step, 0), sentCommands.length);
    sentIndexRef.current = next;
    editCommand(sentCommands[next] ?? '');
    // No suggestions for a recalled line, so the next arrow keeps recalling.
    setDismissed(true);
  }, [submit, suggestions, selected, complete, editCommand]);

  // The input is disabled while the link is down, which drops its focus.
  useEffect(() => {
    if (fill && connected && !loading) inputRef.current?.focus();
  }, [fill, connected, loading]);

  useEffect(() => {
    if (autoScroll && scrollRef.current) {
      scrollRef.current.scrollTop = scrollRef.current.scrollHeight;
    }
  }, [entries, pending, autoScroll]);

  const handleScroll = useCallback(() => {
    if (!scrollRef.current) return;
    const { scrollTop, scrollHeight, clientHeight } = scrollRef.current;
    setAutoScroll(scrollHeight - scrollTop - clientHeight < 40);
  }, []);

  const jumpToBottom = useCallback(() => {
    setAutoScroll(true);
    scrollRef.current?.scrollTo({ top: scrollRef.current.scrollHeight, behavior: 'smooth' });
  }, []);

  if (loading) {
    return (
      <Box sx={sx.consoleRoot(fill)}>
        <Box sx={sx.consoleHeaderRow}>
          <Skeleton variant="text" width={120} height={16} sx={sx.skeletonConsoleFlex} />
          <Skeleton variant="rounded" width={30} height={18} />
        </Box>
        <Box sx={sx.consoleTerminal(fill)}>
          {Array.from({ length: 8 }).map((_, i) => (
            <Box key={i} sx={sx.consoleEntryRow('plain')}>
              <Skeleton variant="text" width={60} height={14} sx={sx.skeletonConsoleDarkTimestamp} />
              <Skeleton variant="text" height={14} sx={sx.skeletonConsoleDarkLine} />
            </Box>
          ))}
        </Box>
      </Box>
    );
  }

  return (
    <Box sx={sx.consoleRoot(fill)}>

      {/* ── Header row ───────────────────────────────────────────────────── */}
      <Box sx={sx.consoleHeaderRow}>
        <Typography variant="subtitle2" sx={sx.consoleTitle}>
          Console Log (tail)
        </Typography>

        {/* Entry count badge */}
        <Chip label={entries.length} size="small" sx={sx.consoleBadge} />

        {/* "↓ Live" chip */}
        {!autoScroll && (
          <Tooltip title="Jump to latest and resume live scroll">
            <Chip label="↓ live" size="small" onClick={jumpToBottom} sx={sx.consoleLiveChip} />
          </Tooltip>
        )}

        {/* Autocomplete switch */}
        <Tooltip title={autocomplete ? 'Turn command suggestions off' : 'Turn command suggestions on'}>
          <Chip
            label={autocomplete ? 'autocomplete on' : 'autocomplete off'}
            size="small"
            onClick={toggleAutocomplete}
            sx={sx.consoleAutocompleteChip(autocomplete)}
          />
        </Tooltip>

        {/* Clear button */}
        <Tooltip title="Clear log">
          <IconButton size="small" onClick={onClear} sx={sx.consoleClearBtn}>
            <Typography sx={sx.consoleClearIcon}>✕</Typography>
          </IconButton>
        </Tooltip>
      </Box>

      {/* ── Terminal body ────────────────────────────────────────────────── */}
      <Box
        ref={scrollRef}
        onScroll={handleScroll}
        onClick={() => setPickedBlock(undefined)}
        sx={sx.consoleTerminal(fill)}
      >
        {entries.length === 0 && pending.length === 0 ? (
          <Typography sx={sx.consoleEmpty}>
            Waiting for log entries…
          </Typography>
        ) : (
          entries.map((entry, i) => {
            const block = blocks[i];
            const time = (
              <Typography component="span" sx={sx.consoleTimestamp}>
                {formatTime(entry)}
              </Typography>
            );
            const message = (
              <Typography component="span" sx={sx.consoleMessage(lineColor(entry.text))}>
                {entry.text.replace(/\n$/, '')}
                {entry.cut && <Box component="span" sx={sx.consoleNote}> … truncated</Box>}
              </Typography>
            );
            const plainState = picked === undefined ? 'plain' : 'dimmed';
            const lostNote = entry.lost !== undefined && (
              <Box sx={sx.consoleEntryRow(plainState)}>
                <Typography component="span" sx={sx.consoleTimestamp} />
                <Typography component="span" sx={sx.consoleNote}>
                  … {entry.lost} {entry.lost === 1 ? 'line' : 'lines'} lost
                </Typography>
              </Box>
            );
            if (block === undefined) {
              return (
                <Fragment key={`${entry.ms}-${i}`}>
                  {lostNote}
                  <Box sx={sx.consoleEntryRow(plainState)}>
                    {time}{message}
                  </Box>
                </Fragment>
              );
            }
            // The first line of a block is its keyboard handle.
            const first = blocks.indexOf(block) === i;
            return (
              <Fragment key={`${entry.ms}-${i}`}>
                {lostNote}
                <Box
                  sx={sx.consoleEntryRow(picked === undefined ? 'block' : picked === block ? 'picked' : 'dimmed')}
                  onClick={(ev: MouseEvent) => { ev.stopPropagation(); pickBlock(block); }}
                  {...(first && {
                    role: 'button',
                    tabIndex: 0,
                    'aria-pressed': picked === block,
                    onKeyDown: (ev: KeyboardEvent) => {
                      if (ev.key !== 'Enter' && ev.key !== ' ') return;
                      ev.preventDefault();
                      pickBlock(block);
                    },
                  })}
                >
                  {time}{message}
                </Box>
              </Fragment>
            );
          })
        )}
        {pending.map((line, i) => (
          <Box key={`pending-${i}`} sx={sx.consoleEntryRow('plain')}>
            <Typography component="span" sx={sx.consoleTimestamp}>sending</Typography>
            <Typography component="span" sx={sx.consolePending}>{line}…</Typography>
          </Box>
        ))}
      </Box>

      <Box sx={sx.consoleInputArea}>
        {/* ── Autocomplete ─────────────────────────────────────────────────── */}
        {suggestions.length > 0 && (
          <Box ref={listRef} role="listbox" aria-label="Matching commands" sx={sx.consoleSuggestions}>
            {suggestions.map((item, i) => (
              <Box
                key={item.name}
                role="option"
                aria-selected={i === selected}
                // mousedown, so the input keeps focus
                onMouseDown={(ev: MouseEvent) => { ev.preventDefault(); complete(item); }}
                sx={sx.consoleSuggestion(i === selected)}
              >
                <Typography component="span" sx={sx.consoleSuggestionName}>{item.name}</Typography>
                <Typography component="span" sx={sx.consoleSuggestionHelp}>{item.help}</Typography>
              </Box>
            ))}
          </Box>
        )}

        {/* ── Command input ────────────────────────────────────────────────── */}
        <Box sx={sx.consoleInputRow}>
          <Typography component="span" sx={sx.consolePrompt}>&gt;</Typography>
          <InputBase
            value={command}
            inputRef={inputRef}
            onChange={(ev) => {
              sentIndexRef.current = sentCommands.length;
              editCommand((ev.target as HTMLInputElement).value);
            }}
            onKeyDown={handleKeyDown}
            disabled={!connected}
            placeholder={connected ? (autocomplete ? 'Type a command: Tab completes, Enter sends' : 'Type a command and press Enter') : 'Not connected'}
            inputProps={{
              'aria-label': 'Command',
              maxLength: COMMAND_MAX_CHARS,
              autoCapitalize: 'off',
              autoCorrect: 'off',
              spellCheck: false,
            }}
            sx={sx.consoleInput}
          />
        </Box>
      </Box>
    </Box>
  );
}
