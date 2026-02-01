#копирует файл projectname.bin и добавляет ему в название версию прошивки (major,minor,patch,build)
import os
import re
import shutil

projectname = "rfid-reader"

def read_version_info(file_path):
    version_info = {}
    with open(file_path, 'r') as file:
        for line in file:
            match = re.match(r'^\s*#define\s+(V_MAJOR|V_MINOR|V_PATCH|V_BUILD)\s+(\d+)', line)
            if match:
                version_info[match.group(1)] = match.group(2)
    return version_info

def add_ver_to_filemane(version_info):
    # Переименовываем и копируем projectname.bin
    v_major = version_info.get('V_MAJOR')
    v_minor = version_info.get('V_MINOR')
    v_patch = version_info.get('V_PATCH')
    v_build = version_info.get('V_BUILD')

    bin_new_name = f'{projectname}_v{v_major}.{v_minor}.{v_patch}_{v_build}.bin'
    
    try:
        shutil.copy(f'build/{projectname}.bin', os.path.join('build', bin_new_name))
    except FileNotFoundError:
        print(f'File {projectname}.bin not found. Skipping.')


def main():
    version_file_path = 'components/common/version.h'
    
    # Считываем информацию о версии
    version_info = read_version_info(version_file_path)
    
    # Копируем файлы в директорию релиза
    add_ver_to_filemane(version_info)


if __name__ == '__main__':
    main()
