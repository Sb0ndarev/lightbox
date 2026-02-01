# скрипт на питоне  который считает из файла version.h 
# значения переменных V_MAJOR, V_MAJOR_PREV, V_MINOR, V_MINOR_PREV, V_PATCH, V_PATCH_PREV, V_BUILD. 
# Если V_MAJOR равен V_MAJOR_PREV и V_MINOR равен V_MINOR_PREV и V_PATCH равен V_PATCH_PREV то 
# инкрементировать V_BUILD и подменить в include/version.h, иначе обнулить V_BUILD и присвоить значения 
# V_MAJOR_PREV = V_MAJOR, V_MINOR_PREV = V_MINOR, V_PATCH_PREV = V_PATCH
import re
file_path = "components/common/version.h"
def read_version(file_path):
    with open(file_path, 'r') as file:
        content = file.read()   
    # print("Содержимое файла:")
    # print(content)  # Отладочный вывод

    # Используем регулярные выражения для поиска значений переменных
    version_info = {}
    for var in ['V_MAJOR', 'V_MAJOR_PREV', 'V_MINOR', 'V_MINOR_PREV', 'V_PATCH', 'V_PATCH_PREV', 'V_BUILD']:
        match = re.search(rf'#define\s+{var}\s+(\d+)', content)
        if match:
            version_info[var] = int(match.group(1))
        else:
            raise ValueError(f"Variable {var} not found in the file.")

    return version_info, content

def write_version(file_path, content):
    with open(file_path, 'w') as file:
        file.write(content)

def update_version(file_path):
    version_info, content = read_version(file_path)

    # Проверяем условия
    if (version_info['V_MAJOR'] == version_info['V_MAJOR_PREV'] and
        version_info['V_MINOR'] == version_info['V_MINOR_PREV'] and
        version_info['V_PATCH'] == version_info['V_PATCH_PREV']):
        # Инкрементируем V_BUILD
        version_info['V_BUILD'] += 1
        #print('inc\n')
    else:
        # Обнуляем V_BUILD и обновляем предыдущие версии
        version_info['V_BUILD'] = 0
        version_info['V_MAJOR_PREV'] = version_info['V_MAJOR']
        version_info['V_MINOR_PREV'] = version_info['V_MINOR']
        version_info['V_PATCH_PREV'] = version_info['V_PATCH']
        #print('null\n')

    # print(version_info)
    # Обновляем содержимое файла
    updated_content = content
    for var in version_info:
        updated_content = re.sub(rf'(#define {var} )\d+', rf'\g<1>{version_info[var]}', updated_content)

    #print(updated_content) #debug
    write_version(file_path, updated_content)

if __name__ == "__main__":
    update_version(file_path)
