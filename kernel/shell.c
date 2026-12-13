#include "terminal.h"
#include "keyboard.h"
#include "io.h"
#include "vga.h"
#include "ata.h"

#define MAX_FILES 64
#define MAX_NAME 32
#define MAX_CONTENT 1024

// --- Système de fichiers virtuel en mémoire ---
typedef struct {
    char name[MAX_NAME];
    char path[MAX_NAME];        // Chemin complet (ex: "/bin", "/test.txt")
    char parent_path[MAX_NAME]; // Chemin du parent (ex: "/", "/bin")
    int is_dir;
    int size;
    char content[MAX_CONTENT];
} FileNode;

#define FS_MAGIC 0x52414745 // "RAGE"
#define FS_LBA 2000

typedef struct {
    uint32_t magic;
    int file_count;
    FileNode file_system[MAX_FILES];
} __attribute__((packed)) FSPersist;

static FileNode file_system[MAX_FILES];
static int file_count = 0;
static char current_path[MAX_NAME] = "/";

// --- Fonctions utilitaires de chaîne (sans libc) ---
static int str_eq(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static int str_prefix(const char* str, const char* prefix) {
    while (*prefix) {
        if (*str++ != *prefix++) return 0;
    }
    return 1;
}

static const char* str_str(const char* haystack, const char* needle) {
    if (!*needle) return haystack;
    for (; *haystack; haystack++) {
        const char *h = haystack, *n = needle;
        while (*h && *n && *h == *n) { h++; n++; }
        if (!*n) return haystack;
    }
    return 0;
}

static void int_to_str(int num, char* str) {
    if (num == 0) { str[0] = '0'; str[1] = '\0'; return; }
    int i = 0, temp = num;
    while (temp > 0) { temp /= 10; i++; }
    str[i] = '\0';
    while (num > 0) { str[--i] = (num % 10) + '0'; num /= 10; }
}

static void strip_trailing_slash(char* str) {
    int len = 0;
    while (str[len] != '\0') len++;
    if (len > 1 && str[len - 1] == '/') str[len - 1] = '\0';
}

static void get_parent_path(const char* path, char* parent) {
    if (str_eq(path, "/")) { parent[0] = '/'; parent[1] = '\0'; return; }
    int len = 0;
    while (path[len] != '\0') len++;
    int last_slash = 0;
    for (int i = len - 1; i >= 0; i--) {
        if (path[i] == '/') { last_slash = i; break; }
    }
    if (last_slash == 0) { parent[0] = '/'; parent[1] = '\0'; }
    else {
        for (int i = 0; i < last_slash; i++) parent[i] = path[i];
        parent[last_slash] = '\0';
    }
}

static void* my_memcpy(void* dest, const void* src, unsigned long n) {
    char* d = (char*)dest;
    const char* s = (const char*)src;
    for (unsigned long i = 0; i < n; i++) d[i] = s[i];
    return dest;
}

static void fs_sync_to_disk(void) {
    static FSPersist persist;
    persist.magic = FS_MAGIC;
    persist.file_count = file_count;
    my_memcpy(persist.file_system, file_system, sizeof(file_system));
    uint8_t* ptr = (uint8_t*)&persist;
    uint32_t total_bytes = sizeof(FSPersist);
    uint8_t sectors = (total_bytes + 511) / 512;
    ata_write_sectors(FS_LBA, sectors, ptr);
}

static void fs_init(void) {
    static FSPersist persist;
    uint32_t total_bytes = sizeof(FSPersist);
    uint8_t sectors = (total_bytes + 511) / 512;

    if (ata_read_sectors(FS_LBA, sectors, &persist) == 0 && persist.magic == FS_MAGIC && persist.file_count > 0 && persist.file_count <= MAX_FILES) {
        file_count = persist.file_count;
        my_memcpy(file_system, persist.file_system, sizeof(file_system));
        return;
    }

    file_count = 0;
    // Racine
    FileNode* root = &file_system[file_count++];
    root->is_dir = 1; root->size = 0; root->content[0] = '\0';
    root->path[0] = '/'; root->path[1] = '\0';
    root->name[0] = '/'; root->name[1] = '\0';
    root->parent_path[0] = '/'; root->parent_path[1] = '\0';

    // Dossier /bin par défaut
    FileNode* bin = &file_system[file_count++];
    bin->is_dir = 1; bin->size = 0; bin->content[0] = '\0';
    bin->path[0] = '/'; bin->path[1] = 'b'; bin->path[2] = 'i'; bin->path[3] = 'n'; bin->path[4] = '\0';
    bin->name[0] = 'b'; bin->name[1] = 'i'; bin->name[2] = 'n'; bin->name[3] = '\0';
    bin->parent_path[0] = '/'; bin->parent_path[1] = '\0';

    // Remplissage du dossier /bin avec shell, ls, cat, echo, cd, mkdir
    const char* bin_files[] = {"shell", "ls", "cat", "echo", "cd", "mkdir"};
    for (int idx = 0; idx < 6; idx++) {
        if (file_count >= MAX_FILES) break;
        FileNode* f = &file_system[file_count++];
        f->is_dir = 0;
        f->size = 0;
        f->content[0] = '\0';
        int i = 0;
        while (bin_files[idx][i] != '\0' && i < MAX_NAME - 1) {
            f->name[i] = bin_files[idx][i];
            i++;
        }
        f->name[i] = '\0';
        f->parent_path[0] = '/';
        f->parent_path[1] = 'b';
        f->parent_path[2] = 'i';
        f->parent_path[3] = 'n';
        f->parent_path[4] = '\0';
        f->path[0] = '/';
        f->path[1] = 'b';
        f->path[2] = 'i';
        f->path[3] = 'n';
        f->path[4] = '/';
        int k = 5;
        int j = 0;
        while (bin_files[idx][j] != '\0' && k < MAX_NAME - 1) {
            f->path[k++] = bin_files[idx][j++];
        }
        f->path[k] = '\0';
    }

    fs_sync_to_disk();
}

void shell_init(void) {
    fs_init();
}

static FileNode* find_dir(const char* path) {
    for (int i = 0; i < file_count; i++) {
        if (file_system[i].is_dir && str_eq(file_system[i].path, path)) return &file_system[i];
    }
    return 0;
}

static FileNode* find_file_by_path(const char* name, const char* parent) {
    for (int i = 0; i < file_count; i++) {
        if (str_eq(file_system[i].name, name) && str_eq(file_system[i].parent_path, parent)) return &file_system[i];
    }
    return 0;
}

// --- Commandes ---
static void cmd_help(void) {
    vga_putchar('\n');
    vga_puts("Commandes disponibles :\n");
    vga_puts("  help                     - Affiche l'aide\n");
    vga_puts("  clear                    - Efface l'ecran\n");
    vga_puts("  ls                       - Liste le contenu du repertoire\n");
    vga_puts("  cd <repertoire>          - Change de repertoire\n");
    vga_puts("  mkdir <nom>              - Cree un repertoire\n");
    vga_puts("  touch <nom>              - Cree un fichier vide\n");
    vga_puts("  cat <fichier>            - Affiche le contenu d'un fichier\n");
    vga_puts("  echo <texte> >> <fichier>- Ecrit le texte dans un fichier\n");
    vga_puts("  rm <nom>                 - Supprime un fichier ou dossier vide\n");
    vga_puts("  reboot / shutdown        - Redemarre ou eteint\n");
}

static void cmd_ls(void) {
    vga_puts("\nContenu de "); vga_puts(current_path); vga_puts(" :\n");
    int found = 0;
    for (int i = 0; i < file_count; i++) {
        if (str_eq(file_system[i].parent_path, current_path)) {
            found = 1;
            vga_puts(file_system[i].is_dir ? "  [DIR]  " : "  [FILE] ");
            vga_puts(file_system[i].name);
            if (!file_system[i].is_dir) {
                vga_puts(" ("); 
                char size_str[16];
                int_to_str(file_system[i].size, size_str);
                vga_puts(size_str);
                vga_puts(" octets)");
            }
            vga_putchar('\n');
        }
    }
    if (!found) vga_puts("  (répertoire vide)\n");
}

static void cmd_cd(const char* args) {
    while (*args == ' ') args++;
    if (*args == '\0') { vga_puts("Usage: cd <repertoire>\n"); return; }
    
    char target_name[MAX_NAME];
    int i = 0;
    while (args[i] != '\0' && i < MAX_NAME - 1) { target_name[i] = args[i]; i++; }
    target_name[i] = '\0';
    strip_trailing_slash(target_name);

    if (str_eq(target_name, "/")) {
        current_path[0] = '/'; current_path[1] = '\0';
        vga_puts("Répertoire actuel : /\n");
        return;
    }
    if (str_eq(target_name, "..")) {
        char parent[MAX_NAME];
        get_parent_path(current_path, parent);
        for (int j = 0; j < MAX_NAME; j++) current_path[j] = parent[j];
        vga_puts("Répertoire actuel : "); vga_puts(current_path); vga_putchar('\n');
        return;
    }

    char target_path[MAX_NAME];
    if (current_path[0] == '/' && current_path[1] == '\0') {
        target_path[0] = '/';
        int k = 0;
        while (target_name[k] != '\0' && k < MAX_NAME - 2) { target_path[k + 1] = target_name[k]; k++; }
        target_path[k + 1] = '\0';
    } else {
        int k = 0;
        while (current_path[k] != '\0' && k < MAX_NAME - 2) { target_path[k] = current_path[k]; k++; }
        target_path[k++] = '/';
        int j = 0;
        while (target_name[j] != '\0' && k < MAX_NAME - 1) { target_path[k++] = target_name[j++]; }
        target_path[k] = '\0';
    }

    if (find_dir(target_path)) {
        for (int j = 0; j < MAX_NAME; j++) current_path[j] = target_path[j];
        vga_puts("Répertoire actuel : "); vga_puts(current_path); vga_putchar('\n');
    } else {
        vga_puts("Erreur : le répertoire '"); vga_puts(target_name); vga_puts("' n'existe pas.\n");
    }
}

static void cmd_mkdir(const char* args) {
    while (*args == ' ') args++;
    if (*args == '\0') { vga_puts("Usage: mkdir <nom>\n"); return; }
    if (file_count >= MAX_FILES) { vga_puts("Erreur : système de fichiers plein.\n"); return; }
    if (find_file_by_path(args, current_path)) { vga_puts("Erreur : ce nom existe déjà.\n"); return; }

    FileNode* new_dir = &file_system[file_count++];
    new_dir->is_dir = 1; new_dir->size = 0; new_dir->content[0] = '\0';
    
    int i = 0;
    while (args[i] != '\0' && i < MAX_NAME - 1) { new_dir->name[i] = args[i]; i++; }
    new_dir->name[i] = '\0';
    for (int j = 0; j < MAX_NAME; j++) new_dir->parent_path[j] = current_path[j];

    if (current_path[0] == '/' && current_path[1] == '\0') {
        new_dir->path[0] = '/';
        int k = 0;
        while (args[k] != '\0' && k < MAX_NAME - 2) { new_dir->path[k + 1] = args[k]; k++; }
        new_dir->path[k + 1] = '\0';
    } else {
        int k = 0;
        while (current_path[k] != '\0' && k < MAX_NAME - 2) { new_dir->path[k] = current_path[k]; k++; }
        new_dir->path[k++] = '/';
        int j = 0;
        while (args[j] != '\0' && k < MAX_NAME - 1) { new_dir->path[k++] = args[j++]; }
        new_dir->path[k] = '\0';
    }
    vga_puts("Répertoire '"); vga_puts(args); vga_puts("' créé.\n");
    fs_sync_to_disk();
}

static void cmd_touch(const char* args) {
    while (*args == ' ') args++;
    if (*args == '\0') { vga_puts("Usage: touch <nom>\n"); return; }
    if (file_count >= MAX_FILES) { vga_puts("Erreur : système de fichiers plein.\n"); return; }
    if (find_file_by_path(args, current_path)) { vga_puts("Fichier existant, date mise à jour.\n"); return; }

    FileNode* new_file = &file_system[file_count++];
    new_file->is_dir = 0; new_file->size = 0; new_file->content[0] = '\0';
    
    int i = 0;
    while (args[i] != '\0' && i < MAX_NAME - 1) { new_file->name[i] = args[i]; i++; }
    new_file->name[i] = '\0';
    for (int j = 0; j < MAX_NAME; j++) new_file->parent_path[j] = current_path[j];

    if (current_path[0] == '/' && current_path[1] == '\0') {
        new_file->path[0] = '/';
        int k = 0;
        while (args[k] != '\0' && k < MAX_NAME - 2) { new_file->path[k + 1] = args[k]; k++; }
        new_file->path[k + 1] = '\0';
    } else {
        int k = 0;
        while (current_path[k] != '\0' && k < MAX_NAME - 2) { new_file->path[k] = current_path[k]; k++; }
        new_file->path[k++] = '/';
        int j = 0;
        while (args[j] != '\0' && k < MAX_NAME - 1) { new_file->path[k++] = args[j++]; }
        new_file->path[k] = '\0';
    }
    vga_puts("Fichier '"); vga_puts(args); vga_puts("' créé.\n");
    fs_sync_to_disk();
}

static void cmd_rm(const char* args) {
    while (*args == ' ') args++;
    if (*args == '\0') { vga_puts("Usage: rm <fichier_ou_repertoire>\n"); return; }

    char target[MAX_NAME];
    int i = 0;
    while (args[i] != '\0' && args[i] != ' ' && i < MAX_NAME - 1) { target[i] = args[i]; i++; }
    target[i] = '\0';
    strip_trailing_slash(target);

    int found_idx = -1;
    for (int j = 0; j < file_count; j++) {
        if (str_eq(file_system[j].name, target) && str_eq(file_system[j].parent_path, current_path)) {
            found_idx = j;
            break;
        }
    }

    if (found_idx == -1) {
        vga_puts("Erreur : '"); vga_puts(target); vga_puts("' introuvable.\n");
        return;
    }

    if (file_system[found_idx].is_dir) {
        char dir_path[MAX_NAME];
        if (str_eq(current_path, "/")) {
            dir_path[0] = '/';
            int k = 0;
            while (target[k] != '\0' && k < MAX_NAME - 2) { dir_path[k + 1] = target[k]; k++; }
            dir_path[k + 1] = '\0';
        } else {
            int k = 0;
            while (current_path[k] != '\0' && k < MAX_NAME - 2) { dir_path[k] = current_path[k]; k++; }
            dir_path[k++] = '/';
            int j = 0;
            while (target[j] != '\0' && k < MAX_NAME - 1) { dir_path[k++] = target[j++]; }
            dir_path[k] = '\0';
        }

        for (int j = 0; j < file_count; j++) {
            if (str_eq(file_system[j].parent_path, dir_path)) {
                vga_puts("Erreur : le répertoire n'est pas vide.\n");
                return;
            }
        }
    }

    for (int j = found_idx; j < file_count - 1; j++) {
        my_memcpy(&file_system[j], &file_system[j + 1], sizeof(FileNode));
    }
    file_count--;

    vga_puts("'"); vga_puts(target); vga_puts("' supprimé.\n");
    fs_sync_to_disk();
}

static void cmd_cat(const char* args) {
    while (*args == ' ') args++;
    if (*args == '\0') { vga_puts("Usage: cat <fichier>\n"); return; }

    FileNode* file = find_file_by_path(args, current_path);
    if (!file) { vga_puts("Erreur : fichier '"); vga_puts(args); vga_puts("' introuvable.\n"); return; }
    if (file->is_dir) { vga_puts("Erreur : '"); vga_puts(args); vga_puts("' est un répertoire.\n"); return; }

    if (file->size == 0) vga_puts("(fichier vide)\n");
    else { vga_puts(file->content); vga_putchar('\n'); }
}

static void cmd_echo(const char* args) {
    const char* redirect = str_str(args, ">>");
    if (redirect) {
        const char* f = redirect + 2;
        while (*f == ' ') f++;
        char filename[MAX_NAME];
        int i = 0;
        while (*f && *f != ' ' && *f != '\n' && *f != '\r' && i < MAX_NAME - 1) { filename[i++] = *f++; }
        filename[i] = '\0';
        strip_trailing_slash(filename);

        char text[MAX_CONTENT];
        int len = redirect - args;
        while (len > 0 && args[len - 1] == ' ') len--;
        if (len > MAX_CONTENT - 1) len = MAX_CONTENT - 1;
        for (int j = 0; j < len; j++) text[j] = args[j];
        text[len] = '\0';

        FileNode* file = find_file_by_path(filename, current_path);
        if (!file) {
            if (file_count >= MAX_FILES) { vga_puts("Erreur : système de fichiers plein.\n"); return; }
            file = &file_system[file_count++];
            file->is_dir = 0; file->size = 0;
            
            int k = 0;
            while (filename[k] != '\0' && k < MAX_NAME - 1) { file->name[k] = filename[k]; k++; }
            file->name[k] = '\0';
            for (int j = 0; j < MAX_NAME; j++) file->parent_path[j] = current_path[j];

            if (current_path[0] == '/' && current_path[1] == '\0') {
                file->path[0] = '/';
                int m = 0;
                while (filename[m] != '\0' && m < MAX_NAME - 2) { file->path[m + 1] = filename[m]; m++; }
                file->path[m + 1] = '\0';
            } else {
                int m = 0;
                while (current_path[m] != '\0' && m < MAX_NAME - 2) { file->path[m] = current_path[m]; m++; }
                file->path[m++] = '/';
                int n = 0;
                while (filename[n] != '\0' && m < MAX_NAME - 1) { file->path[m++] = filename[n++]; }
                file->path[m] = '\0';
            }
        }

        int current_size = file->size;
        int text_len = 0;
        while (text[text_len] != '\0') text_len++;

        if (current_size + text_len + 1 < MAX_CONTENT) {
            for (int j = 0; j < text_len; j++) file->content[current_size + j] = text[j];
            file->content[current_size + text_len] = '\n';
            file->content[current_size + text_len + 1] = '\0';
            file->size = current_size + text_len + 1;
            vga_puts("Écriture dans '"); vga_puts(filename); vga_puts("' réussie.\n");
            fs_sync_to_disk();
        } else {
            vga_puts("Erreur : fichier trop petit.\n");
        }
    } else {
        vga_puts(args); vga_putchar('\n');
    }
}

static void cmd_reboot(void) {
    vga_puts("Redemarrage...\n");
    while (inb(0x64) & 0x02);
    outb(0x64, 0xFE);
    for (;;) __asm__ volatile ("hlt");
}

static void cmd_halt(void) {
    vga_puts("CPU halted. Machine arretee avec succes.\n");
    __asm__ volatile ("cli");
    for (;;) __asm__ volatile ("hlt");
}

void shell_execute(const char* cmd) {
    while (*cmd == ' ') cmd++;
    if (*cmd == '\0') return;

    if (str_eq(cmd, "help")) cmd_help();
    else if (str_eq(cmd, "clear")) vga_clear();
    else if (str_eq(cmd, "reboot")) cmd_reboot();
    else if (str_eq(cmd, "shutdown")) cmd_halt();
    else if (str_eq(cmd, "ls")) cmd_ls();
    else if (str_prefix(cmd, "cd ")) cmd_cd(cmd + 3);
    else if (str_prefix(cmd, "mkdir ")) cmd_mkdir(cmd + 6);
    else if (str_prefix(cmd, "touch ")) cmd_touch(cmd + 6);
    else if (str_prefix(cmd, "cat ")) cmd_cat(cmd + 4);
    else if (str_prefix(cmd, "echo ")) cmd_echo(cmd + 5);
    else if (str_prefix(cmd, "rm ")) cmd_rm(cmd + 3);
    else {
        vga_puts("Commande inconnue : "); vga_puts(cmd); vga_putchar('\n');
    }
}

// N'oublie pas d'appeler fs_init() au démarrage de ton OS !
// Tu peux l'ajouter dans kernel.c juste avant terminal_init();