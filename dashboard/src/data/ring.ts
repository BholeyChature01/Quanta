/** Fixed-capacity FIFO: pushing past capacity drops the oldest item. */
export class Ring<T> {
  private buf: T[] = [];
  private start = 0;
  constructor(readonly capacity: number) {}

  get length(): number {
    return this.buf.length;
  }
  push(v: T): void {
    if (this.buf.length < this.capacity) this.buf.push(v);
    else {
      this.buf[this.start] = v;
      this.start = (this.start + 1) % this.capacity;
    }
  }
  /** Oldest first. */
  toArray(): T[] {
    return this.buf.slice(this.start).concat(this.buf.slice(0, this.start));
  }
  last(): T | undefined {
    if (!this.buf.length) return undefined;
    return this.buf[(this.start + this.buf.length - 1) % this.buf.length];
  }
}
