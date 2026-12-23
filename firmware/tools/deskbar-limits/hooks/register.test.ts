import { expect, mock, test } from 'claude-code/testing'

const FIVE = { kind: 'five_hour', percentUsed: 56, resetsAt: '2026-12-23T04:10:00.000Z' }
const WEEK = { kind: 'seven_day', percentUsed: 8, resetsAt: '2026-12-24T03:00:00.000Z' }
const CONTEXT = { window: 200000 } as never

test('changed limits go to the bar, and only those', async ($, on) => {
  const ran: (readonly string[])[] = []

  mock.env(on, { HOME: '/Users/me' })
  on('session.measure', (_, e) => ({ changed: e.changed }))
  on('process.run', (_, e) => {
    ran.push(e.argv)
    return { value: { exitCode: 0, stdout: '', stderr: '' } }
  })

  await $.session.measure({ context: CONTEXT, rateLimits: [FIVE, WEEK], changed: ['context', 'rateLimits'] })
  expect(ran.length).toBe(1)
  expect(ran[0].slice(0, 4)).toEqual(['/usr/bin/python3', '-I', '/Users/me/.claude/deskbar/claude_light.py', 'limits'])
  expect(JSON.parse(ran[0][4])).toEqual([FIVE, WEEK])

  await $.session.measure({ context: CONTEXT, rateLimits: [FIVE, WEEK], changed: ['context'] })
  await $.session.measure({ context: CONTEXT, rateLimits: [], changed: ['rateLimits'] })
  expect(ran.length).toBe(1)
})

test('without the script nothing happens', async ($, on) => {
  mock.env(on, { HOME: '/Users/me' })
  on('session.measure', (_, e) => ({ changed: e.changed }))
  on('process.run', () => ({ deny: 'no such file' }))

  const done = await $.session.measure({ context: CONTEXT, rateLimits: [FIVE], changed: ['rateLimits'] })
  expect(done.changed).toEqual(['rateLimits'])
})
