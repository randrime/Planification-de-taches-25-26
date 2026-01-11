#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <endian.h>
#include <pwd.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>

#include "communication.h"
#include "request.h"
#include "tadmor.h"
#include <util.h>

#define PATH_MAX 4096


char *default_dir(){
    static char path[256];
    const char *user = getenv("USER");
    
    if(user == NULL){
        struct passwd *pw = getpwuid(getuid());
        user =pw->pw_name;
    }
    
    snprintf(path, sizeof(path), "/tmp/%s/erraid/pipes", user);
    return path;
}

// Ouvrir un pipe client
static int open_pipe_client(const char *path, int flags) {
    int fd = open(path, flags);
    if (fd < 0) {

        perror("open fifo");
        exit(EXIT_FAILURE);
    }
    return fd;
}



// Envoyer une requête
static void send_request(int req_fd, uint16_t opcode, uint64_t task_id) {
    uint16_t opcode_be = htobe16(opcode);

    if (write_all(req_fd, &opcode_be, sizeof(opcode_be)) != sizeof(opcode_be)) {
        perror("write opcode");
        exit(EXIT_FAILURE);
    }

    // envoyer task_id uniquement si nécessaire
    if (opcode == 0x5458 || // TIMES_EXITCODES
        opcode == 0x534f || // STDOUT
        opcode == 0x5345 || // STDERR
        opcode == 0x524d) { // RM
        uint64_t task_id_be = htobe64(task_id);
        if (write_all(req_fd, &task_id_be, sizeof(task_id_be)) != sizeof(task_id_be)) {
            perror("write task");
            exit(EXIT_FAILURE);
        }
    }
}

//creer un commande simple -c
static void send_create(int fd, options *opt){
    //le timing
    uint64_t min_be = htobe64(opt->timing.minutes);
    write_all(fd, &min_be, 8);
    
    uint32_t hrs_be = htobe32(opt->timing.hours);
    write_all(fd, &hrs_be, 4);
    
    write_all(fd, &opt->timing.daysofweek, 1);

    uint16_t type = htobe16(0x5349); 
    write_all(fd, &type, 2);

    uint32_t argc_be = htobe32(opt->cmd_argc);
    write_all(fd, &argc_be, 4);

    for(int i = 0; i < opt->cmd_argc; i++){
        uint32_t len = strlen(opt->cmd_argv[i]);
        uint32_t len_be = htobe32(len);
        write_all(fd, &len_be, 4);
        write_all(fd, opt->cmd_argv[i], len);
    }
}

// Recevoir une réponse
static void receive_reply(int rep_fd, uint16_t opcode) {
    uint16_t anstype;
    uint32_t len_be;
    uint32_t count_be;
    ssize_t r;

    r = read_all(rep_fd, &anstype, sizeof(anstype));
    if (r <= 0) { 
        //perror("type lecture reponse"); 
        exit(1); 
    }
    anstype = be16toh(anstype);

    if(anstype == 0x4552) { // ER
        //recup la longuer
        if(read_all(rep_fd, &len_be, 4) ==4){
            uint32_t len = be32toh(len_be);
            char *err = malloc(len+1);
            if(len > 0){
                read_all(rep_fd, err, len);
            }
            err[len] = '\0';
            fprintf(stderr, "%s", err); 
            free(err);
        }
        exit(1); 
    }
    
    // on regarde si c'est une réponse spéciale pour TIMES_EXITCODES
    if (opcode == 0x5458) {
        read_all(rep_fd, &count_be, 4);
        uint32_t count = be32toh(count_be);

        for (uint32_t i = 0; i < count; i++) {
            uint64_t time_be;
            uint16_t exit_be;

            read_all(rep_fd, &time_be, 8);
            read_all(rep_fd, &exit_be, 2);

            time_t t = be64toh(time_be);
            int exitcode = be16toh(exit_be);

            struct tm tm;
            localtime_r(&t, &tm);

            char buf[64]; 
            strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm); 
            // printf("%s %d\n", buf, exitcode); 
            int n =snprintf(NULL, 0, "%s %d\n", buf, exitcode); 
            char *out = malloc(n + 1); 
            snprintf(out, n + 1, "%s %d\n", buf, exitcode); 
            write(STDOUT_FILENO, out, n); 
            free(out);
        }
        return;
    }

    if(opcode == 0x4c53){ //list
        uint32_t num_tasks_be;
        //apres le OK on lit le nb de taches
        if(read_all(rep_fd, &num_tasks_be, 4) != 4)return;
        uint32_t num_tasks = be32toh(num_tasks_be);

        for(uint32_t i=0; i<num_tasks; i++){
            uint64_t id, mins;
            uint32_t hours;
            uint8_t days;
             
            if(read_all(rep_fd, &id, 8) != 8) break;
            id = be64toh(id);
            if(read_all(rep_fd, &mins, 8) != 8) break;
            mins = be64toh(mins);
            if(read_all(rep_fd, &hours, 4) != 4) break;
            hours = be32toh(hours);
            if(read_all(rep_fd, &days, 1) != 1) break;
             
            char id_str[32];
            int n = snprintf(id_str, sizeof(id_str), "%lu: ", id);
            write(STDOUT_FILENO, id_str, n);
            
            print_timing_value(mins, 60);
            write(STDOUT_FILENO, " ", 1);
            print_timing_value((uint64_t)hours, 24);
            write(STDOUT_FILENO, " ", 1);
            print_timing_value((uint64_t)days, 7);
            write(STDOUT_FILENO, " ", 1);
                          
            uint16_t type;
            read_all(rep_fd, &type, 2);
            type = be16toh(type); 
            uint32_t argc;
            read_all(rep_fd, &argc, 4);
            argc = be32toh(argc);
             
            if(type == 0x5351){ //sequence
                for(uint32_t i=0; i<argc; i++){
                    uint16_t st; uint32_t sc;
                    if(read_all(rep_fd, &st, 2) != 2) exit(1);
                    st = be16toh(st);
                    if(read_all(rep_fd, &sc, 4) != 4) exit(1);
                    sc = be32toh(sc);
                    read_print_cmd(rep_fd, st, sc);
                    if(i< argc-1) write(STDOUT_FILENO, " ; ", 3);
                }
            }else{
                read_print_cmd(rep_fd, type, argc);
            }
            write(STDOUT_FILENO, "\n", 1);
        }
        return;
    }

    r = read_all(rep_fd, &len_be, sizeof(len_be));
    if (r <= 0) { 
        perror("longueur reponse lecture"); 
        exit(1); 
    }

    uint32_t len = be32toh(len_be);

    char *buffer = malloc(len + 1);
    if (!buffer) { 
        fprintf(stderr, "problème malloc \n"); 
        exit(1); 
    }

    r = read_all(rep_fd, buffer, len);
    if (r != len) { 
        perror("erreur réponse"); 
        free(buffer); 
        exit(1); 
    }
    
    //buffer[len] = '\0';
    fwrite(buffer, 1, len, stdout);
    free(buffer);
}

// Usage
static void usage(const char *prog) {
    fprintf(stderr, "Usage:\n");
    fprintf(stderr, "  %s -l\n", prog);
    fprintf(stderr, "  %s -o <task_id>\n", prog);
    fprintf(stderr, "  %s -e <task_id>\n", prog);
    fprintf(stderr, "  %s -x <task_id>\n", prog);
    fprintf(stderr, "  %s -q <task_id>\n", prog);
    fprintf(stderr, "  %s -p <dir> [other opts] \n", prog);
    exit(EXIT_FAILURE);
}

options parse_args(int argc, char **argv){
    options opt ={0}; //on initialise la struct à 0
    int op; //stocker l'option

    const char *usr = getenv("USER"); //recup nom utilisateur
    if(!usr) usr = "pas trouvé";

    opt.pipes_dir = malloc(PATH_MAX);
    snprintf(opt.pipes_dir, PATH_MAX, "/tmp/%s/erraid/pipes", usr); //chjemin par défaut

    //valeurs par defaut
    opt.timing.minutes = 0; 
    opt.timing.hours = 0;
    opt.timing.daysofweek = 0;

    while((op = getopt(argc, argv,"+lx:o:e:p:qcm:H:d:sr"))!= -1){
        switch(op){
            case 'l': 
                opt.list = 1; 
                break;
            case 'x': 
                opt.times = 1; 
                opt.taskid = strtoull(optarg, NULL, 10); 
                break;
            case 'o': 
                opt.stdout = 1; 
                opt.taskid = strtoull(optarg, NULL, 10); 
                break;
            case 'e': 
                opt.stderr = 1; 
                opt.taskid = strtoull(optarg, NULL, 10); 
                break;
            case 'p': 
                free(opt.pipes_dir);
                opt.pipes_dir = strdup(optarg); 
                break;
            case 'q': 
                opt.terminate = 1; 
                break; 
            case 'c':
                opt.create = 1;
                break;
            case 'r':
                opt.remove = 1;
                break;
            case 's':
                opt.combine = 1;
                break;
            case 'm':
                opt.timing.minutes = strtoull(optarg, NULL, 0); //converti en unsgined long
                break;
            case 'H':
                opt.timing.hours = (uint32_t)strtoull(optarg, NULL, 0);
                break;
            case 'd':
                opt.timing.daysofweek = (uint8_t)strtoull(optarg, NULL, 0);
                break;
            default: 
                exit(EXIT_FAILURE);
        }
    }
    
    if(opt.create && optind<argc){ //s'il reste des opts apres avoir traitees celles de timing
        opt.cmd_argc = argc-optind; //on calcule le nb d'args
        opt.cmd_argv = &argv[optind]; //on se place sur la prochaine cmd
    }

    if(opt.combine && optind<argc){ //si c'est option -s
        opt.combine_argc = argc-optind; //combien d'args apres -s
        opt.combine_taskids = malloc(sizeof(uint64_t)*opt.combine_argc);
        for(int i=0; i<opt.combine_argc; i++){ //tab pour les ids
            opt.combine_taskids[i] = strtoull(argv[optind+i], NULL, 10);
        }
    }

    return opt;
}

int main(int argc, char *argv[]) {
    setbuf(stdout, NULL); // Désactiver le buffer stdout pour éviter les désynchronisations printf/write
    options opt =parse_args(argc, argv);

    char *pipes_dir=opt.pipes_dir;


    uint16_t opcode;
    uint64_t id = opt.taskid;

    if (opt.list) {
        opcode = 0x4c53; // LIST
    } else if (opt.stdout) {
        opcode = 0x534f; // STDOUT
    } else if (opt.stderr){
        opcode = 0x5345; // STDERR
    } else if (opt.times) {
        opcode = 0x5458; // TIMES_EXITCODES
    } else if (opt.terminate) {
        opcode = 0x4b49; // TERMINATE
    } else if(opt.create){
        opcode = 0x4352; // CREATE
    } else if(opt.remove){
        opcode = 0x524d; // REMOVE
    } else if(opt.combine){
        opcode = 0x4342; // COMBINE
    } else {
        usage(argv[0]);
    }

    if(pipes_dir == NULL){
        pipes_dir = default_dir();
    }

    // utiliser les FIFO définis dans communication.h
    char req_path[256], rep_path[256];
    snprintf(req_path, sizeof(req_path), "%s/%s", pipes_dir, REQUEST);
    snprintf(rep_path, sizeof(rep_path), "%s/%s", pipes_dir, REPLY);
   
    int req_fd = open_pipe_client(req_path, O_WRONLY);
    int rep_fd = open_pipe_client(rep_path, O_RDONLY);

    send_request(req_fd, opcode, id);
    if(opcode == 0x4352){
        send_create(req_fd, &opt);
    } else if(opcode == 0x4342){
        //envoi type pipeline
        uint16_t type = TYPE_PI;
        uint16_t type_be = htobe16(type);
        write_all(req_fd, &type_be, 2);
        //le timing
        uint64_t min_be = htobe64(opt.timing.minutes);
        write_all(req_fd, &min_be, 8);
        uint32_t hrs_be = htobe32(opt.timing.hours);
        write_all(req_fd, &hrs_be, 4);
        write_all(req_fd, &opt.timing.daysofweek, 1);
        //le nb de tasks
        uint32_t n_be = htobe32(opt.combine_argc);
        write_all(req_fd, &n_be, 4);
        //les task ids
        for(int i=0; i<opt.combine_argc; i++){
            uint64_t tid_be = htobe64(opt.combine_taskids[i]);
            write_all(req_fd, &tid_be, 8);
        }
    }
    receive_reply(rep_fd, opcode);

    close(req_fd);
    close(rep_fd);
    free(opt.pipes_dir);
    if(opt.combine_taskids) free(opt.combine_taskids);
    return 0;
}