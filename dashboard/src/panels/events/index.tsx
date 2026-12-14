import { selectFeed } from '../../data/selectors';
import { useDash } from '../../data/store';

/** What changed and when (engine time), newest first. */
export function EventsPanel() {
  const feed = useDash(selectFeed);
  if (!feed.length) return <div className="q-empty"><b>No events yet</b>Mode changes, link faults and robot connections show up here.</div>;
  return (
    <div className="q-feed" role="log" aria-live="polite">
      {feed.slice().reverse().map((f, i) => (
        <div className="q-feed-item" key={feed.length - i}>
          <span className="q-feed-time">{(f.t_ms / 1000).toFixed(1)} s</span>
          <span className={`q-dot q-dot-${f.kind === 'info' ? 'none' : f.kind}`} />
          <span>{f.text}</span>
        </div>
      ))}
    </div>
  );
}
