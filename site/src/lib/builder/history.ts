// Undo and redo over immutable snapshots. The caller records the state BEFORE each change; edits that
// carry the same coalescing key in quick succession (typing in one field) count as one step.

export class History<T> {
  private undoStack: T[] = [];
  private redoStack: T[] = [];
  private lastKey: string | null = null;
  private lastAt = 0;
  private readonly limit: number;
  private readonly clock: () => number;
  private readonly windowMs: number;

  constructor(limit = 200, windowMs = 1000, clock: () => number = Date.now) {
    this.limit = limit;
    this.windowMs = windowMs;
    this.clock = clock;
  }

  /** Remember `before` as the state to return to. A change with the same `key` within the window as the
   * previous one is folded into it (nothing new is remembered). */
  record(before: T, key: string | null = null): void {
    const now = this.clock();
    const fold = key !== null && key === this.lastKey && now - this.lastAt <= this.windowMs && this.undoStack.length > 0;
    this.lastKey = key;
    this.lastAt = now;
    if (fold) return;
    this.undoStack.push(before);
    if (this.undoStack.length > this.limit) this.undoStack.shift();
    this.redoStack = [];
  }

  get canUndo(): boolean { return this.undoStack.length > 0; }
  get canRedo(): boolean { return this.redoStack.length > 0; }

  /** The state before the last change (and keeps `current` for redo), or null. */
  undo(current: T): T | null {
    const prev = this.undoStack.pop();
    if (prev === undefined) return null;
    this.redoStack.push(current);
    this.lastKey = null;
    return prev;
  }

  redo(current: T): T | null {
    const next = this.redoStack.pop();
    if (next === undefined) return null;
    this.undoStack.push(current);
    this.lastKey = null;
    return next;
  }

  clear(): void {
    this.undoStack = [];
    this.redoStack = [];
    this.lastKey = null;
  }
}
