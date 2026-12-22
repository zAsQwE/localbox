"""Install and incrementally update the dedicated LocalBox controller Git repository."""
if __package__:
    from .i18n import tr
    from .update import update_lock
else:
    from i18n import tr
    from update import update_lock

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

REPOSITORY = 'zAsQwE/localbox-controller'
URL = 'https://github.com/' + REPOSITORY + '.git'
BRANCH = 'main'
REQUIRED = ('index.html', 'app.js', 'style.css', 'play.html', 'play.js')


def client_ready(target):
    client = Path(target) / 'client'
    return (client.is_dir() and not client.is_symlink() and
            all((client / name).is_file() and not (client / name).is_symlink() for name in REQUIRED) and
            (client / 'main').is_dir() and not (client / 'main').is_symlink() and
            (client / '.localbox-ru.json').is_file() and not (client / '.localbox-ru.json').is_symlink())


def find_git(target):
    target = Path(target)
    try:
        settings = json.loads((target / 'launcher/install-paths.json').read_text(encoding='utf-8-sig'))
        candidate = settings.get('git')
        if candidate and Path(candidate).is_file():
            return str(Path(candidate).resolve())
    except (OSError, ValueError, TypeError):
        pass
    for folder in ('runtime/git/cmd', 'runtime/git/bin', 'runtime/bin', 'runtime'):
        candidate = target / folder / ('git.exe' if os.name == 'nt' else 'git')
        if candidate.is_file():
            return str(candidate.resolve())
    executable = shutil.which('git')
    if not executable:
        raise RuntimeError(tr('Не найден Git для установки и обновления клиента.'))
    return executable


def git(target, arguments, cwd=None, log=None):
    env = {**os.environ, 'GIT_TERMINAL_PROMPT': '0', 'GCM_INTERACTIVE': 'never'}
    command = [find_git(target), *arguments]
    options = dict(cwd=cwd, env=env, encoding='utf-8', errors='replace',
                   creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    if log is None:
        result = subprocess.run(command, capture_output=True, timeout=90, **options)
        if result.returncode:
            raise RuntimeError(result.stderr.strip() or tr('Команда Git завершилась с ошибкой.'))
        return result.stdout.strip()
    process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **options)
    tail = []
    try:
        for line in process.stdout:
            message = line.strip()
            if message:
                tail.append(message)
                tail = tail[-8:]
                log(message)
        if process.wait():
            raise RuntimeError('\n'.join(tail) or tr('Команда Git завершилась с ошибкой.'))
    finally:
        process.stdout.close()
        if process.poll() is None:
            process.terminate()
            process.wait()
    return ''


def normalize_remote(value):
    value = value.strip().rstrip('/')
    if value.startswith('git@github.com:'):
        value = 'https://github.com/' + value.split(':', 1)[1]
    return value.removesuffix('.git').lower()


def is_checkout(target):
    target = Path(target).resolve()
    client = target / 'client'
    if client.is_symlink():
        raise ValueError(tr('Папка client не должна быть символической ссылкой.'))
    if not (client / '.git').exists():
        return False
    top = Path(git(target, ['rev-parse', '--show-toplevel'], cwd=client)).resolve()
    if top != client:
        return False
    origin = git(target, ['remote', 'get-url', 'origin'], cwd=client)
    if normalize_remote(origin) != normalize_remote(URL):
        raise ValueError(tr('В папке client находится другой Git-репозиторий. Его файлы сохранены.'))
    return True


def remote_revision(target):
    output = git(target, ['ls-remote', '--exit-code', URL, 'refs/heads/' + BRANCH])
    fields = output.split()
    if len(fields) != 2 or fields[1] != 'refs/heads/' + BRANCH:
        raise RuntimeError(tr('Git не вернул версию клиента.'))
    return fields[0]


def check_update(target):
    target = Path(target).resolve()
    checkout = is_checkout(target)
    current = git(target, ['rev-parse', 'HEAD'], cwd=target / 'client') if checkout else None
    revision = remote_revision(target)
    return {'available': current != revision, 'installed': checkout, 'current': current, 'revision': revision,
            'repository': REPOSITORY}


def validate_tree(target, client, ref='HEAD'):
    required = (*REQUIRED, '.localbox-ru.json')
    listing = git(target, ['ls-tree', ref, '--', *required, 'main'], cwd=client)
    entries = {}
    for line in listing.splitlines():
        info, name = line.split('\t', 1)
        entries[name] = info.split()[:2]
    for name in required:
        if entries.get(name) not in (['100644', 'blob'], ['100755', 'blob']):
            raise ValueError(tr('В репозитории клиента отсутствуют необходимые файлы.'))
    if entries.get('main') != ['040000', 'tree']:
        raise ValueError(tr('В репозитории клиента отсутствуют игровые модули.'))


def _clone(target, log):
    client = target / 'client'
    with tempfile.TemporaryDirectory(prefix='.localbox-client-', dir=target) as folder:
        stage = Path(folder) / 'client'
        log(tr('Клонирую клиент из {0}…', REPOSITORY))
        git(target, ['clone', '--depth', '1', '--single-branch', '--branch', BRANCH, '--no-tags',
                     '--progress', '--', URL, str(stage)], log=log)
        validate_tree(target, stage)
        for name in REQUIRED:
            if (stage / name).is_symlink():
                raise ValueError(tr('Файлы клиента не должны быть символическими ссылками.'))
        backup = None
        if client.exists():
            backup = Path(tempfile.mkdtemp(prefix='.localbox-client-backup-', dir=target)) / 'client'
            client.replace(backup)
        try:
            stage.replace(client)
        except BaseException:
            if backup is not None:
                backup.replace(client)
            raise
        if backup is not None:
            log(tr('Прежняя папка клиента сохранена: {0}', backup))
    return client


def _sync(target, log):
    state = check_update(target)
    if not state['available']:
        log(tr('Клиент уже обновлён.'))
        return {**state, 'updated': False}
    client = target / 'client'
    if not state['installed']:
        _clone(target, log)
    else:
        # Never reset the user's files or discard their commits.
        changed = git(target, ['status', '--porcelain', '--untracked-files=no'], cwd=client)
        if changed:
            raise RuntimeError(tr('В клиенте есть локальные изменения. Сохраните их перед обновлением; файлы не изменены.'))
        log(tr('Докачиваю изменения клиента…'))
        git(target, ['fetch', '--no-tags', '--progress', 'origin', BRANCH], cwd=client, log=log)
        validate_tree(target, client, 'FETCH_HEAD')
        if git(target, ['rev-list', 'FETCH_HEAD..HEAD'], cwd=client):
            raise RuntimeError(tr('В клиенте есть локальные изменения. Сохраните их перед обновлением; файлы не изменены.'))
        git(target, ['merge', '--ff-only', '--no-edit', 'FETCH_HEAD'], cwd=client, log=log)
    revision = git(target, ['rev-parse', 'HEAD'], cwd=client)
    manifest = client / '.localbox-ru.json'
    if manifest.is_file() and not manifest.is_symlink():
        os.utime(manifest, None)  # Refresh the running server's resource catalog.
    log(tr('Клиент обновлён.'))
    return {**state, 'updated': True, 'current': revision, 'revision': revision}


def sync_client(target, log=print):
    target = Path(target).resolve()
    target.mkdir(parents=True, exist_ok=True)
    with update_lock(target):
        return _sync(target, log)


def install_client(target, runtime_dir=None, source=None, log=print):
    target = Path(target).resolve()
    target.mkdir(parents=True, exist_ok=True)
    with update_lock(target):
        # A complete portable client is usable offline. Explicit updates still
        # adopt it as a Git checkout when the user requests an update.
        if client_ready(target):
            log(tr('Единый клиент уже установлен.'))
        else:
            _sync(target, log)
        legacy = target / 'client-ru'
        if legacy.is_dir() and not legacy.is_symlink() and client_ready(target):
            # Preserve old translation data outside the unified checkout.
            backup = Path(tempfile.mkdtemp(prefix='.localbox-client-backup-', dir=target)) / legacy.name
            legacy.replace(backup)
            log(tr('Прежняя папка клиента сохранена: {0}', backup))
    return target / 'client'


def update_client(target, log=print):
    sync_client(target, log)
    return Path(target).resolve() / 'client'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=tr('Установка и обновление клиента LocalBox через Git.'))
    parser.add_argument('--target', type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument('--update', action='store_true')
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    try:
        if args.check:
            print(json.dumps(check_update(args.target), ensure_ascii=False))
        else:
            sync_client(args.target, log=lambda message: print(message, flush=True))
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as failure:
        parser.exit(1, tr('Не удалось обновить client: {0}\n', failure))
