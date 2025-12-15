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

#include "communication.h"
#include "request.h"
#include "tadmor.h"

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

struct command2* receive_command(int fd){
    char path_type[1024];
    char path_argv[1024];

    int fd_type;
    int fd_argc;

    uint16_t type;
    struct command2 *cmd = malloc(sizeof(*cmd));

    if(!cmd){
        perror("malloc cmd");
        exit(1);
    }

    cmd->sous_commandes = NULL;
    cmd->argv = NULL;

    //lecture type
    if(read(fd, &cmd->type,sizeof(uint16_t))<0){
        perror("read type");
        return NULL;
    }
    cmd->type = be16toh(cmd->type);
    //printf("type client 0x%04" PRIX16 "\n", cmd->type);

    if(read(fd, &cmd->argc, sizeof(uint32_t))<0){
        perror("read argc");
        exit(1);
    }
    cmd->argc = be32toh(cmd->argc);
    //printf("argc client : %u\n",cmd->argc);

    if(cmd->type == 0x5349){
        //printf("if client\n");
        cmd->sous_commandes = malloc(cmd->argc*sizeof(struct command));

        cmd->argv = malloc(cmd->argc*sizeof(argv_type));

        for(size_t i = 0; i<cmd->argc;i++){ //on parcourt les arguments(entier + string), l'entier c'est le nb de char du string
            read(fd, &cmd->argv[i].str_size, sizeof(uint32_t));

            cmd->argv[i].str_size = be32toh(cmd->argv[i].str_size);
            
            cmd->argv[i].str = malloc(sizeof(uint8_t)*cmd->argv[i].str_size); //on alloue de la memeoire pour le string

            for(size_t j = 0; j<cmd->argv[i].str_size; j++){ //parcours du string à la position i                
                read(fd, &cmd->argv[i].str[j], sizeof(uint8_t)); //on lit chaque char à la posiiton j du string
            }
            //printf("str client : %.*s\n",cmd->argv[i].str_size,cmd->argv[i].str);
        }
    }
    //cmd->type = type;
    return cmd;
}
 struct command2* commandline(uint16_t type, int fd, struct command2* cmd){
    if(cmd->type!=0x5349){//si c'est une commande SQ
        uint16_t nb_cmd = 0;
        if(read(fd, &nb_cmd,sizeof(uint16_t))<0){//on lit le nb de commandes
            perror("read type");
            return NULL;
        }
        struct command2 * tmp_cmd = cmd;

        for(int i=0; i<nb_cmd; i++){
            
            tmp_cmd->sous_commandes = malloc(cmd->argc*sizeof(struct command));
            tmp_cmd = tmp->sous_commandes;
            if(read(fd, cmd->sous_commandes->type,sizeof(uint16_t))<0){//on lit le nb de commandes
                perror("read type");
                return NULL;
            }
        }
    }
        
    }

 }

// Recevoir une réponse
static void receive_reply(int rep_fd) {
    uint16_t anstype;
    uint32_t len_be;
    ssize_t r;

    r = read_all(rep_fd, &anstype, sizeof(anstype));
    if (r <= 0) { 
        perror("type lecture reponse"); 
        exit(1); 
    }
    anstype = be16toh(anstype);

    if(anstype == 0x4552) { // ER
        fprintf(stderr, "Erreur reçue du démon\n");
        exit(1); 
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

    buffer[len] = '\0';
    printf("%s", buffer);
    free(buffer);
}

void receive_reply_list(int rep_fd) {
    uint16_t anstype = 0;
    uint32_t count = 0; //nb de thaces
    struct command2 **cmd;

    int n = read(rep_fd, &anstype, sizeof(uint16_t)); //lecture OK
    anstype = be16toh(anstype);
    //printf("anstrype du client : %x\n", anstype);

    if(anstype == (uint16_t)0x4f4b){
        read(rep_fd, &count, sizeof(uint32_t)); //lecture nb de task

        count = be32toh(count);
        //printf("nb tasks client: %d\n",count);

        cmd = malloc(count*sizeof(struct command2*));
        for(uint32_t i = 0; i <count; i++){
            cmd[i] =NULL;
        }        

        uint64_t task_id = 0;
        timing_type *res_timing = malloc(sizeof(timing_type));

        for(size_t i = 0; i<count; i++){
            int n = read(rep_fd, &task_id, sizeof(uint64_t));
            if(n<0){//lectire task_id
                perror("read task_id");
                exit(1);
            } 
            task_id = be64toh(task_id);
            //printf("task_id client : %d\n", task_id);

            if(read(rep_fd, &res_timing->minutes, sizeof(uint64_t))<0){//lecture minutes
                perror("read minutes");
                exit(1);
            }
            res_timing->minutes = be64toh(res_timing->minutes);
//printf("0x%016" PRIX64 "\n", res_timing->minutes);

            if(read(rep_fd, &res_timing->hours, sizeof(uint32_t))<0){ //lecture heures
                perror("read hours");
                exit(1);
            }
            res_timing->hours = be32toh(res_timing->hours);
            //printf("0x%08" PRIX32 "\n", res_timing->hours);

            if(read(rep_fd, &res_timing->daysofweek, sizeof(uint8_t))<0){//lecture jour de la semaine
                perror("read daysofweek");
                exit(1);
            } 
            //printf("0x%02" PRIX8 "\n", res_timing->daysofweek);



            cmd[i]=receive_command(rep_fd);

            //printf("task_id : %lu\n", task_id);
            print_the_command(cmd[i]);
            //printf("%d: %d %d %d %d\n", task_id,res_timing->minutes,res_timing->hours,res_timing->daysofweek,cmd[i]);
        }
    }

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

    while((op = getopt(argc, argv,"lx:o:e:p:q"))!= -1){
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
            default: 
                exit(EXIT_FAILURE);
        }
    }
    return opt;
}

int main(int argc, char *argv[]) {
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

    //printf("%d %s %s\n",opcode,req_path,rep_path);
    send_request(req_fd, opcode, id);
    
    if(opcode == 0x4c53){
        receive_reply_list(rep_fd);
    }else{
        receive_reply(rep_fd);
    }
    close(req_fd);
    close(rep_fd);
    return 0;
}