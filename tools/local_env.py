"""The console's address: $VITA_HOST, else tools/local.env or ~/.config/openfuel.env (tools/local.env.example)."""
import os


def vita_host():
    value = os.environ.get('VITA_HOST', '')
    for path in (os.path.join(os.path.dirname(os.path.abspath(__file__)), 'local.env'),
                 os.path.expanduser('~/.config/openfuel.env'),
                 os.path.expanduser('~/.config/fuel-vita.env')):  # its name before 2026-12-29
        if value or not os.path.isfile(path):
            continue
        with open(path, encoding='utf-8') as f:
            for line in f:
                name, _, rest = line.strip().partition('=')
                if name == 'VITA_HOST':
                    value = rest
    return value
