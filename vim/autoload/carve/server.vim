vim9script
# The channel to git-carve-serve, one server per repository. A request is
# a dict with the operation in op and its fields, the answer a dict with
# ok, err, warn, msg and the fields of the operation (git-carve-serve(1)).
# Each request has an id, which its answer repeats. Only this module
# starts processes, as spawn.c in git carve.

# The protocol this plugin speaks.
const PROTOCOL = 1

# The running servers by the top of their repository, and their hello.
var servers: dict<job> = {}
var hellos: dict<dict<any>> = {}
var next_id = 0
# A request whose answer did not come in time, by top: {id, op}. The
# server goes on with it (killing it could leave its undo entry
# unwritten) and gets nothing else until it answers.
var pending: dict<dict<any>> = {}
# What to call when a pending request is answered, by top.
var on_done: dict<func> = {}
# Servers whose view closed while a request was pending, by top: they
# finish it (no other request is sent to their repository until then) and
# end, and the next request starts a new one.
var closing: dict<bool> = {}
# The lines a server sent while Vim was waiting for something else (a
# late answer), by channel. Vim drops such lines on a channel without a
# callback, and reads them here instead.
var queues: dict<list<string>> = {}

def Key(ch: channel): string
  return string(ch_info(ch).id)
enddef

# The top of the plugin: its bin/ has the git-carve-serve that make
# install-vim (or make vim-plugin) put there.
const ROOT = expand('<sfile>:p:h:h:h')

# The git-carve-serve to start: g:carve_serve, else the plugin's own, else
# the one in PATH.
def Serve(): string
  if exists('g:carve_serve')
    return g:carve_serve
  endif
  var own = ROOT .. '/bin/git-carve-serve'
  return executable(own) ? own : 'git-carve-serve'
enddef

def Timeout(): number
  return get(g:, 'carve_timeout', 60000)
enddef

# The answer with id from ch, other answers (late ones given up on)
# skipped, or {} when none comes within ms.
def Read(ch: channel, id: string, ms: number): dict<any>
  var q = get(queues, Key(ch), [])
  while !empty(q)
    var a = json_decode(remove(q, 0))
    if get(a, 'id', '') == id
      return a
    endif
  endwhile
  var until = reltime()
  while true
    var left = ms - float2nr(reltimefloat(reltime(until)) * 1000)
    # at least 1 ms: with 0 only what Vim read already is looked at, and
    # it reads a channel without a callback only here. ch_read waits for
    # the end of the line, which a long answer can reach in parts
    var line = ch_read(ch, {timeout: max([left, 1])})
    if line == ''
      return {}
    endif
    var a = json_decode(line)
    if get(a, 'id', '') == id
      return a
    endif
  endwhile
  return {}
enddef

# The answer to req, or {ok: false, lost: true} when it did not come in
# time: the server is still at it, and req stays pending.
def Send(top: string, j: job, req: dict<any>): dict<any>
  var ch = job_getchannel(j)
  if ch_status(ch) != 'open'
    return {ok: false, lost: true, err: 'carve: git-carve-serve is gone'}
  endif
  next_id += 1
  var id = string(next_id)
  ch_sendraw(ch, json_encode(extend(copy(req), {id: id})) .. "\n")
  var a = Read(ch, id, Timeout())
  if empty(a)
    pending[top] = {id: id, op: get(req, 'op', '')}
    timer_start(500, (t) => Poll(top, t), {repeat: -1})
    return {ok: false, lost: true,
      err: 'carve: git-carve-serve is still at "' .. get(req, 'op', '')
        .. '": the view is read again when it is done'}
  endif
  return a
enddef

# Wait for the answer of the pending request of top, and once it is in
# say so and call on_done.
def Poll(top: string, timer: number)
  if !has_key(pending, top) || !has_key(servers, top)
    timer_stop(timer)
    return
  endif
  var p = pending[top]
  var a = Read(job_getchannel(servers[top]), p.id, 0)
  if empty(a) && job_status(servers[top]) == 'run'
    return
  endif
  timer_stop(timer)
  remove(pending, top)
  if has_key(closing, top)
    remove(closing, top)
    remove(servers, top)
  endif
  if has_key(on_done, top)
    on_done[top](p.op, a)
  endif
enddef

# Call Done(op, answer) when a request of top that was not answered in
# time is (the answer is {} when the server ended instead).
export def WhenDone(top: string, Done: func)
  on_done[top] = Done
enddef

# A server for the repository dir is in. Returns its hello (with top), or
# throws when there is none.
export def Open(dir: string): dict<any>
  if !executable(Serve())
    throw 'carve: ' .. Serve() .. ' not found (make install-vim, or set g:carve_serve)'
  endif
  # stoponexit: a request in the middle when Vim quits is finished, its
  # undo entry too, and the server ends when its input does
  var j = job_start([Serve()], {cwd: dir, mode: 'nl', err_io: 'null',
    stoponexit: '', callback: (c, l) => add(queues[Key(c)], l)})
  if job_status(j) != 'run'
    throw 'carve: cannot start ' .. Serve()
  endif
  queues[Key(job_getchannel(j))] = []
  # the plugin asks the server's questions (ask in an answer)
  var hello = Send('', j, {op: 'hello', asks: true})
  if get(hello, 'lost', false)
    job_stop(j, 'kill')
    remove(pending, '')
    throw 'carve: no repository to serve in ' .. dir .. ' (not in a git repository?)'
  endif
  if get(hello, 'carve', 0) != PROTOCOL
    job_stop(j, 'kill')
    throw 'carve: git-carve-serve speaks protocol ' .. string(get(hello, 'carve', '?'))
      .. ', this plugin ' .. PROTOCOL .. '. Update git-carve or the plugin.'
  endif
  # one server per repository: a second for the same one goes again, also
  # while the first finishes a request after its view closed
  var top = hello.top
  if has_key(servers, top) && (job_status(servers[top]) == 'run' || has_key(pending, top))
    job_stop(j, 'kill')
    return hellos[top]
  endif
  servers[top] = j
  hellos[top] = hello
  return hello
enddef

# The answer of the server of top to req, a server started when it has
# none. While a request is pending nothing is sent: the answer says the
# server is busy.
export def Request(top: string, req: dict<any>): dict<any>
  if has_key(pending, top)
    return {ok: false, busy: true,
      err: 'carve: git-carve-serve is still at "' .. pending[top].op .. '"'}
  endif
  if !has_key(servers, top) || job_status(servers[top]) != 'run'
    Open(top)
  endif
  return Send(top, servers[top], req)
enddef

# Stop the server of top, when the last view of it closes. A pending
# request is let finish, and stays registered until it has: a view opened
# again meanwhile sends nothing (Request says busy). The server ends when
# its input does.
export def Stop(top: string)
  if !has_key(servers, top)
    return
  endif
  if has_key(pending, top)
    closing[top] = true
    ch_close_in(job_getchannel(servers[top]))
    return
  endif
  job_stop(servers[top], 'kill')
  remove(servers, top)
enddef
