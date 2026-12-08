"""Reading and safely writing the small JSON and text files in the data folder."""
import json
import os
import tempfile


def data_dir():
    return os.environ.get('MIDNIGHT_DIR') or os.path.join(os.environ['APPDATA'], 'Midnight')


def online(folder=None):
    """False when "Online lookups" is off in Midnight's settings: then nothing may be asked on the web."""
    return not os.path.exists(os.path.join(folder or data_dir(), 'no_online'))


def moved(path, folder):
    """A saved file path whose file is gone, found again by its name in folder (the data folder was moved or renamed).
    Otherwise path as it is."""
    if not path or os.path.exists(path):
        return path
    # only a file that sat in a folder of that name (art, lyrics): an unrelated cover.jpg elsewhere is not ours
    if os.path.basename(os.path.dirname(path)).lower() != os.path.basename(os.path.normpath(folder)).lower():
        return path
    again = os.path.join(folder, os.path.basename(path))
    return again if os.path.isfile(again) else path


def read_json(path):
    """The JSON object in path, or {} when the file is missing, broken or not an object."""
    try:
        with open(path, encoding='utf-8') as f:
            data = json.load(f)
    except (OSError, ValueError, UnicodeDecodeError):
        return {}
    return data if isinstance(data, dict) else {}


def write_text(path, text):
    """Writes through a temporary file and a rename, so a reader never sees a half-written file."""
    folder = os.path.dirname(path) or '.'
    os.makedirs(folder, exist_ok=True)
    temp_path = None
    try:
        with tempfile.NamedTemporaryFile('w', dir=folder, prefix=os.path.basename(path) + '.', suffix='.tmp',
                                         delete=False, encoding='utf-8', newline='') as f:
            temp_path = f.name
            f.write(text)
        os.replace(temp_path, path)
    except BaseException:
        if temp_path:
            try:
                os.unlink(temp_path)
            except OSError:
                pass
        raise


def write_json(path, data):
    write_text(path, json.dumps(data, ensure_ascii=False))
