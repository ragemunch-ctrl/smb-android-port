#!/usr/bin/env python3
"""Super Meat Boy -> Android, from your own copy of the PC game.

Run port.exe (or `python port.py`), point it at your game folder, wait a few minutes, install the APK on your phone.
Your game files are only read. Nothing from the game is stored in this project."""
import argparse, os, re, shutil, subprocess, sys, tempfile, traceback
sys.dont_write_bytecode = True
FROZEN = getattr(sys, 'frozen', False)
ROOT = getattr(sys, '_MEIPASS', os.path.dirname(os.path.abspath(__file__)))      # where android/, host/, recompiler/ are
sys.path.insert(0, ROOT); sys.path.insert(0, os.path.join(ROOT, 'recompiler'))
OUT_DIR = os.path.dirname(os.path.abspath(sys.executable)) if FROZEN else os.path.dirname(os.path.abspath(__file__))


def say(m='', end='\n'):
    print(m, end=end, flush=True)


def step(n, total, text):
    say('\n[%d/%d] %s' % (n, total, text))


def ask(q, assume_yes):
    if assume_yes:
        say(q + ' [y]')
        return True
    try:
        return input(q + ' [Y/n] ').strip().lower() in ('', 'y', 'yes')
    except EOFError:
        return False


def find_game(hint):
    cands = [hint] if hint else []
    for pf in (os.environ.get('ProgramFiles(x86)'), os.environ.get('ProgramFiles'), 'C:\\', 'D:\\', 'E:\\'):
        if pf:
            cands += [os.path.join(pf, r) for r in ('Steam\\steamapps\\common\\Super Meat Boy', 'SteamLibrary\\steamapps\\common\\Super Meat Boy')]
    for c in cands:
        if not c:
            continue
        for sub in ('', 'SuperMeatBoy'):
            d = os.path.join(c, sub)
            if os.path.isfile(os.path.join(d, 'SuperMeatBoy.exe')) and os.path.isfile(os.path.join(d, 'gamedata.dat')):
                return d
    return None


def pick_folder():
    try:
        import tkinter, tkinter.filedialog
        r = tkinter.Tk(); r.withdraw(); r.attributes('-topmost', True)
        d = tkinter.filedialog.askdirectory(title='Select your Super Meat Boy game folder (the one with SuperMeatBoy.exe)')
        r.destroy()
        return d or None
    except Exception:
        try:
            return input('Paste the path of your Super Meat Boy game folder: ').strip().strip('"') or None
        except EOFError:
            return None


def scrub(text):
    """Remove the user's name from paths so an error report is safe to post."""
    for v in (os.environ.get('USERNAME'), os.path.basename(os.path.expanduser('~'))):
        if v:
            text = re.sub(re.escape(v), 'USER', text, flags=re.I)
    return text


def write_report(exc_text):
    log = os.path.join(OUT_DIR, 'port-error-report.txt')
    tail = ''
    import fetch_tools
    bl = os.path.join(fetch_tools.home(), 'work', 'src', 'android', 'build', 'build_log.txt')
    if os.path.exists(bl):
        tail = '\n--- end of build log ---\n' + ''.join(open(bl, errors='replace').readlines()[-60:])
    open(log, 'w', encoding='utf-8').write(scrub('smb-android-port error report\n\n' + exc_text + tail))
    return log


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--game', help='folder that contains SuperMeatBoy.exe and gamedata.dat')
    ap.add_argument('--yes', action='store_true', help='answer yes to the download questions')
    ap.add_argument('--generate-only', action='store_true', help='only translate the game code (any OS), do not build the APK')
    ap.add_argument('--force', action='store_true', help='continue even if SuperMeatBoy.exe is not the supported version')
    a = ap.parse_args()
    import fetch_tools, generate
    work = os.path.join(fetch_tools.home(), 'work')
    total = 3 if a.generate_only else 4

    say('Super Meat Boy -> Android\n')
    step(1, total, 'Checking your game files')
    game = find_game(a.game) or (None if a.game else find_game(pick_folder()))
    if not game:
        say('Could not find your game folder. It must contain SuperMeatBoy.exe and gamedata.dat.')
        say('Run again and choose it, or:  port.exe --game "C:\\path\\to\\Super Meat Boy"')
        return 1
    say('  game folder: ' + game)
    try:
        import capstone  # noqa: F401
    except ImportError:
        say('The Python package "capstone" is needed (python -m pip install capstone).')
        return 1

    if not a.generate_only:
        if os.name != 'nt':
            say('Building the APK is set up for Windows. Use --generate-only here.')
            return 1
        need = 2.0
        java = fetch_tools.find_java(); sdk = fetch_tools.find_sdk()
        if not java or not sdk:
            need += 2.0
        if fetch_tools.free_gb(fetch_tools.home()) < need:
            say('Not enough free disk space: about %.0f GB is needed.' % need)
            return 1
        if not java or not sdk:
            say('\nThe Android build tools are missing on this PC:')
            if not java:
                say('  - Java 17 (about 190 MB, from adoptium.net)')
            if not sdk:
                say('  - Android NDK, build-tools and platform 34 (about 700 MB, from Google)')
            say('They will be saved in ' + fetch_tools.home() + ' and used only by this tool; nothing is installed system-wide.')
            if not sdk:
                say('By continuing you agree to the Android SDK licence terms: ' + fetch_tools.LICENSE_URL)
            if not ask('Download them now?', a.yes):
                say('Stopped. Install Android Studio yourself, or run again and answer yes.')
                return 1

    step(2, total, 'Translating the game code to C')
    r = generate.main(os.path.join(game, 'SuperMeatBoy.exe'), os.path.join(work, 'gen'), a.force,
                      os.path.join(ROOT, 'recompiler', 'runtime.h'), say)
    if r or a.generate_only:
        return r

    step(3, total, 'Getting the Android build tools')
    if not java:
        java = fetch_tools.install_jdk(say)
    if not sdk:
        sdk = fetch_tools.install_sdk(java, say, a.yes)
    say('  Java: ' + java); say('  Android SDK: ' + sdk)

    step(4, total, 'Compiling and packaging the app (a few minutes)')
    src = os.path.join(work, 'src')
    for d in ('android', 'host'):
        shutil.copytree(os.path.join(ROOT, d), os.path.join(src, d), dirs_exist_ok=True)   # keeps android/build (and the signing key)
    env = dict(os.environ, JAVA_HOME=java, ANDROID_HOME=sdk)
    ps = ['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', os.path.join(src, 'android', 'build.ps1'),
          '-Game', game, '-Gen', os.path.join(work, 'gen')]
    r = subprocess.call(ps, env=env)
    apk = os.path.join(src, 'android', 'build', 'SuperMeatBoy.apk')
    if r != 0 or not os.path.exists(apk):
        raise RuntimeError('The build failed (build.ps1 returned %s).' % r)
    dest = os.path.join(OUT_DIR, 'SuperMeatBoy.apk')
    shutil.copyfile(apk, dest)
    say('\nDone!  ' + dest)
    say('Copy it to your phone and install it. Installing a newer build over an old one keeps your saves.')
    say('It contains your own game files, so keep it to yourself.')
    return 0


if __name__ == '__main__':
    code = 1
    try:
        code = main()
    except KeyboardInterrupt:
        say('\nCancelled.')
    except Exception:
        txt = traceback.format_exc()
        say('\nSomething went wrong: ' + str(sys.exc_info()[1]))
        try:
            say('A report you can post when asking for help (no personal info) was saved to: ' + write_report(txt))
        except Exception:
            say(scrub(txt))
    if FROZEN or os.environ.get('SMB_PAUSE'):
        try:
            input('\nPress Enter to close.')
        except EOFError:
            pass
    sys.exit(code)
