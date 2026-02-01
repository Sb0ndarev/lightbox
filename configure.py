# Скрипт для автоматической подкачки и конфигурации зависимых проектов
import os
import json
import shutil
import subprocess

# Путь к папке с подкаталогами
base_path = 'subprojects'
data = {}

def clearFolder():
    # Проходим по всем элементам в указанной директории
    for item in os.listdir(base_path):
        item_path = os.path.join(base_path, item)
        # Проверяем, является ли элемент папкой
        if os.path.isdir(item_path):
            shutil.rmtree(item_path)  # Удаляем папку и все ее содержимое
            print(f'Удалена папка: {item_path}')

def readConfig():
    global data
    # Проходим по всем файлам в указанной директории
    for root, dirs, files in os.walk('.'):
        for file in files:
            if file.endswith('.json'):
                json_path = os.path.join(root, file)
                # Читаем содержимое JSON файла
                with open(json_path, 'r') as f:
                    try:
                        # Загружаем данные из JSON и добавляем их в глобальную переменную
                        json_data = json.load(f)
                        data[file] = json_data  # Сохраняем данные по имени файла
                        
                    except json.JSONDecodeError:
                        print(f'Ошибка при чтении JSON файла: {json_path}')

def cloneRepository():
    global data  # Объявляем, что используем глобальную переменную data
    for filename, repo_data in data.items():
        # Предполагаем, что git-repository и revision находятся на верхнем уровне
        git_repository = repo_data.get('git_repository')
        revision = repo_data.get('revision')
        
        if git_repository and revision:
            # Формируем команду для клонирования
            clone_command = f'git clone {git_repository} --branch {revision}'
            print(f'\033[92mКлонирование: {git_repository} с ревизией {revision}\033[0m')

            # Выполняем команду
            try:
                subprocess.run(clone_command, shell=True, check=True)
            except subprocess.CalledProcessError as e:
                print(f'Ошибка при клонировании {git_repository}: {e}')                      

def configure():
    global data  # Объявляем, что используем глобальную переменную data
    for filename, repo_data in data.items():
        # Предполагаем, что имя репозитория можно извлечь из git_repository
        git_repository = repo_data.get('git_repository')
        
        if git_repository:
            # Извлекаем имя директории репозитория из URL
            repo_name = git_repository.split('/')[-1].replace('.git', '')
            
            # Переходим в директорию репозитория
            if os.path.isdir(repo_name):
                os.chdir(repo_name)
                configure_cmd = repo_data.get('configure_cmd')
                
                if configure_cmd:
                    print(f'\033[94mВыполнение в {repo_name}: {configure_cmd}\033[0m')
                    try:
                        subprocess.run(configure_cmd, shell=True, check=True)
                    except subprocess.CalledProcessError as e:
                        print(f'Ошибка при выполнении команды конфигурации для {repo_name}: {e}')
                else:
                    print(f'Конфигурация не требуется для {repo_name}.')
                
                # Возвращаемся в исходную директорию
                os.chdir('..')
            else:
                print(f'Директория {repo_name} не найдена.')


if __name__ == '__main__':
    # Удаляем старые файлы
    clearFolder()
    # Меняем текущую рабочую директорию на base_path
    os.chdir(base_path)
    #Читаем JSON
    readConfig()
    # Клонируем проекты-зависимости
    cloneRepository()
    # Проводим конфигурацию каждого субпроекта если это требуется
    configure()