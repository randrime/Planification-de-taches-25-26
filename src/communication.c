#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <signal.h>
#include <errno.h>
#include <inttypes.h>
#include <poll.h>

#include <communication.h>
#include <request.h>
#include <util.h>

int stop = 0;

void terminate_handler(int sig){
	(void)sig;
	stop = 1;
}

char *dir_rec(const char *path, mode_t mode){//fonction pour construire recursivement le répertoire de tubes
    struct stat st;

    char *res = malloc(sizeof(path));

    for(size_t i = 0; i<strlen(path)+1;i++){
        //printf("un autre print\n");
        if(path[i] !='/' && path[i] !='\0'){
            res[i]=path[i];
        }else{
            res[i]='\0';
            //printf("%s bbbb\n", res);
            if(stat(res,&st)==-1){
                if(mkdir(res,mode)!=0){
                    perror("mkdir");
                    }
            }
            res[i]='/';
        }
    }
}


//creation repo + tubes + ouverture tubes
communication_pipes *init_pipes(char *pipes_dir){    
    communication_pipes *pipes1 = malloc(sizeof(communication_pipes));
    if(pipes1 == NULL){
        perror("malloc");
        return NULL;
    }
    
    pipes1->request_fd = -1;
    pipes1->reply_fd = -1;
    pipes1->pipes = strdup(pipes_dir);
    if(pipes1->pipes == NULL){
        perror("strdup");
        free(pipes1);
        return NULL;
    }
    
    //on vérifie si c'est un repo
    struct stat st;
    if(stat(pipes_dir, &st) == 0){
        if(!S_ISDIR(st.st_mode)){
            free(pipes1->pipes);
            free(pipes1);
            return NULL;
        }
        //printf("repo existe deja\n");
    }else{
        //printf("%s\n",pipes_dir);
        dir_rec(pipes_dir,st.st_mode);
        }
        //printf("repo créé\n");
    
    char request_path[512];
    char reply_path[512];

    snprintf(request_path, sizeof(request_path), "%s/%s", pipes_dir, REQUEST);
    snprintf(reply_path, sizeof(reply_path), "%s/%s", pipes_dir, REPLY);
    
    //on supp les anciens tubes
    unlink(request_path);
    unlink(reply_path);
    
    //on crée les tubes
    printf("création tube requete : %s\n", request_path);
    printf("%s\n",request_path);

    if(mkfifo(request_path, 0600) <0){
        perror("mkfifo request");
        free(pipes1->pipes);
        free(pipes1);
        return NULL;
    }
    
    printf("création tube réponse : %s\n", reply_path);
    if(mkfifo(reply_path, 0600) <0){
        perror("mkfifo reply");
        unlink(request_path);
        free(pipes1->pipes);
        free(pipes1);
        return NULL;
    }

    printf("ouverture tube requete\n");
    pipes1->request_fd = open(request_path, O_RDONLY | O_NONBLOCK);
    printf("open\n");
    if(pipes1->request_fd <0){
        perror("open request pipe");
        unlink(request_path);
        unlink(reply_path);
        free(pipes1->pipes);
        free(pipes1);
        return NULL;
    }
    
    printf("ouverture tube reponse\n");
    pipes1->reply_fd = open(reply_path, O_RDWR | O_NONBLOCK);
    if(pipes1->reply_fd < 0){
        perror("open reply pipe");
        close(pipes1->request_fd);
        unlink(request_path);
        unlink(reply_path);
        free(pipes1->pipes);
        free(pipes1);
        return NULL;
    }
    printf("fd :eeee\n");
    return pipes1;
}

void free_pipes(communication_pipes *pipes) {
    if(pipes == NULL){
    	return;
    }

//on ferme les descripteurs s'ils sont ouverts
    if(pipes->request_fd !=-1){
    	close(pipes->request_fd);
    }

    if(pipes->reply_fd != -1){
    	close(pipes->reply_fd);
    }
    
    //chemins pour supprimer
    char request_path[256];
    char reply_path[256];
    snprintf(request_path, sizeof(request_path), "%s/%s", pipes->pipes, REQUEST);
    snprintf(reply_path, sizeof(reply_path), "%s/%s", pipes->pipes, REPLY);
    
    //supprimer fichiers des tubes
    unlink(request_path);
    unlink(reply_path);
    
    free(pipes->pipes);
    free(pipes);
}

//arrêt du démon quand avec ctrl
void signal_handlers(void){
    struct sigaction action;

    memset(&action, 0, sizeof(action));
    action.sa_handler = terminate_handler;
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
}

//fonction pour lecture requête depuis le tube de requêtes envoyée par tadmor
int read_request(communication_pipes *pipes, request_t *request){

    if(!pipes) return -1;

    uint16_t opcode_be =0; 

    ssize_t r = read_all(pipes->request_fd, &opcode_be, sizeof(opcode_be)); 

    if(r == 0){ //le client a fermé le pipe
        return 0 ; 
    }

    if(r < 0){
        if(errno == EAGAIN || errno == EWOULDBLOCK){
            return 0 ; //pas de données à lire
        }else{
            perror("erreur lors de la lecture de l'opcode\n");
            return -1; 
        }
    }
        

    if(r != sizeof(opcode_be)){
        fprintf (stderr, "erreur : lecture incomplète de l'opcode\n");
        return -1; 
    }

    //conversion en little-endian
    request->opcode = be16toh(opcode_be);
    request->task_id = 0 ; 

    printf("[debug] opcode_be=0x%04x\n", request->opcode);

    if(request->opcode == 0x5458 /*TX*/ || request->opcode == 0x534f /*SO*/ || request->opcode == 0x5345 /*SE*/ || request->opcode == 0x524D /*RM*/){
        uint64_t task_id_be;
        ssize_t r2 = read_all(pipes->request_fd, &task_id_be, sizeof(task_id_be));

        if(r2 < 0){
            if(errno == EAGAIN || errno == EWOULDBLOCK){
                return 0 ; 
            }else{
                perror("erreur lors de la lecture du task_id\n");
                return -1; 
            }
        }

        if(r2 != sizeof(task_id_be)){
            fprintf (stderr, "erreur : lecture incomplète du task_id\n");
            return -1; 
        }

        //conversion en little-endian
        request->task_id = be64toh(task_id_be);
        //fprintf(stderr, "[daemon] opcode=0x%04x task_id=%" PRIu64 "\n", request->opcode, request->task_id);
        //printf("[daemon] opcode=0x%04x task_id=%" PRIu64 "\n", request->opcode, request->task_id);
    }
    return 1 ; //lecture réussie
}

//ecriture et lecture complète pour contourner le pb avec id
ssize_t read_all(int fd, void *buf, size_t len){
    uint8_t *p=buf;
    size_t left=len;
    
    printf("avant le while\n");
    while(left > 0){ //tant qu'on a pas tout lu
        ssize_t w = read(fd, p, left);
        if(w<0){
            printf("w < 0\n");
            if(errno == EINTR) continue; //si on est interrompu par un signal
            return -1;
        }
        if(w==0){
            break; //fin de fichier
        }
        p+=w;
        left -=(size_t)w;
    }
    printf("%lu %lu aaaaaaaa\n",left, len);
    return (size_t)(len - left); //nb d'octets lus (len - left car left est le nb d'octets restants à lire)
}

ssize_t write_all(int fd, const void *buf, size_t len){
    uint8_t *p=buf;
    size_t left=len;
    while(left > 0){ //tant qu'on a pas tout écrit
        ssize_t w=write(fd, p, left);
        if(w<0){
            if(errno ==EINTR) continue;
            return -1;
        }
        if(w==0) break; //rien d'écrit
        p+=w;
        if (w==0) return -1;
        left -=(size_t)w;
    }
    return (ssize_t)len;
}

//fonction pour envoyer une réponse via le tube de réponses
int send_reply(communication_pipes *pipes, uint16_t anstype, void *data, size_t data_len){
    if(!pipes) return -1;
    //convertir anstype en big-endian
    uint16_t anstype_be = htobe16(anstype);
    uint32_t len_be= htobe32((uint32_t)data_len);

    //envoyer anstype
    ssize_t w = write_all (pipes->reply_fd, &anstype_be, sizeof(anstype_be)); 
    ssize_t l = write_all (pipes->reply_fd, &len_be, sizeof(len_be)); 
    
    if(w < 0){
        perror("erreur lors de l'écriture de l'anstype\n");
        return -1;
    }
    
    if((size_t)w != sizeof(anstype_be)){
        fprintf (stderr, "erreur : écriture incomplète de l'anstype\n");
        return -1;
    }

    if((size_t)l !=sizeof(len_be)){
        fprintf (stderr, "erreur : écriture incomplète de la longueur\n");
        return -1;
    }

    //envoyer les données si elles existent
    if(data != NULL && data_len > 0){
        ssize_t w2 = write_all (pipes->reply_fd, data, data_len);
        
        if(w2 < 0){
            perror("erreur lors de l'écriture des données\n");
            return -1;
        }
    }
    return 0; //envoi réussi
}