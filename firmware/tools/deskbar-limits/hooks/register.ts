import type { Register } from 'claude-code'

// Tells the bar on the desk how much of the plan is left: the two figures of
// Claude Code's own usage display, whenever one of them moves a whole point.
// It draws nothing, changes nothing and reads nothing else of the session.
export const register: Register = on => {
  on('session.measure', async ($, e, next) => {
    const seen = await next(e)

    if (e.changed.includes('rateLimits') && e.rateLimits.length > 0) {
      const home = await $.env.get('HOME')
      const windows = e.rateLimits.map(({ kind, percentUsed, resetsAt }) => ({ kind, percentUsed, resetsAt }))

      await $.process
        .run(['/usr/bin/python3', '-I', `${home}/.claude/deskbar/claude_light.py`, 'limits', JSON.stringify(windows)], { timeoutMs: 10_000 })
        .catch(() => undefined) // no bar, no script: nothing to do
    }

    return seen
  })
}
