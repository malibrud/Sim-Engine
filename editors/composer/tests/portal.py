# A stand-in for xdg-desktop-portal, for the `dialogs` part of the tests on Linux: python3 portal.py DIR.
# It writes what it was asked to DIR/asked, and does what the lines of DIR/answer say, one a request:
#   0 URI        answers that; 1 and 2 are cancelled and ended in another way
#   later 0 URI  the same, half a second later
#   early 0 URI  the same, before it has said that it heard
#   error        has no file dialogs
#   silent       says nothing
#   gone         takes the request, and ends
import os, sys
import dbus, dbus.lowlevel, dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

folder = sys.argv[1]
DBusGMainLoop(set_as_default=True)
bus = dbus.SessionBus()

def respond(to, path, line):
    code, _, uri = line.partition(' ')
    m = dbus.lowlevel.SignalMessage(path, 'org.freedesktop.portal.Request', 'Response')
    m.set_destination(to)
    results = dbus.Dictionary({'choices': dbus.Array([], signature='(ss)')}, signature='sv')
    if uri: results['uris'] = dbus.Array([uri], signature='s')
    m.append(dbus.UInt32(int(code)), results, signature='ua{sv}')
    bus.send_message(m)

class Portal(dbus.service.Object):
    count = 0
    def ask(self, kind, parent, title, options, sender, ok, bad):
        Portal.count += 1
        path = '/org/freedesktop/portal/desktop/request/x/t%d' % Portal.count
        with open(folder + '/answer') as f: line, _, rest = f.read().partition('\n')
        with open(folder + '/answer', 'w') as f: f.write(rest)
        said = [kind, 'parent ' + parent, 'title ' + title]
        for name, value in sorted(options.items()):
            if name == 'current_folder': value = bytes(value)
            elif name == 'filters': value = '; '.join('%s = %s' % (n, ' '.join('%d:%s' % g for g in globs)) for n, globs in value)
            said.append('%s %s' % (name, value))
        with open(folder + '/asked', 'a') as f: f.write('\n'.join(said) + '\n')
        word, _, tail = line.partition(' ')
        if word == 'silent': return
        if word == 'error': return bad(dbus.DBusException('no such interface', name='org.freedesktop.DBus.Error.UnknownMethod'))
        if word == 'early': respond(sender, path, tail)
        ok(dbus.ObjectPath(path))
        if word == 'gone': GLib.timeout_add(200, lambda: os._exit(0))
        elif word == 'later': GLib.timeout_add(500, lambda: respond(sender, path, tail))
        elif word != 'early':
            respond(sender, '/somebody/elses', '0 file:///wrong.se')
            respond(sender, path, line)
    @dbus.service.method('org.freedesktop.portal.FileChooser', 'ssa{sv}', 'o', sender_keyword='sender', async_callbacks=('ok', 'bad'))
    def OpenFile(self, parent, title, options, sender, ok, bad): self.ask('open', parent, title, options, sender, ok, bad)
    @dbus.service.method('org.freedesktop.portal.FileChooser', 'ssa{sv}', 'o', sender_keyword='sender', async_callbacks=('ok', 'bad'))
    def SaveFile(self, parent, title, options, sender, ok, bad): self.ask('save', parent, title, options, sender, ok, bad)

portal = Portal(bus, '/org/freedesktop/portal/desktop')
name = dbus.service.BusName('org.freedesktop.portal.Desktop', bus)
open(folder + '/ready', 'w').close()
GLib.MainLoop().run()
