#include <stdint.h>
#include <unistd.h>
#include <stdio.h>   
#include <stdlib.h>
#include <endian.h>
#include <fcntl.h>
#include <time.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <pwd.h>


#include "request.h"
#include "util.h"
#include "exec.h"
#include "types.h"
#include <communication.h>

static char *run_dir = NULL; //répertoire d'exécution qui sert à construire le chemin des tubes
static communication_pipes *pipes = NULL;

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

struct command2* read_command(uint64_t task_id){
	char path_type[1024];
	char path_argv[1024];

	int fd_type;
	int fd_argc;

	uint16_t type;
    uint32_t argc;
    struct command2 *cmd = malloc(sizeof(*cmd));

    if(!cmd){
    	perror("malloc cmd");
    	exit(1);
    }


    //pour type
	snprintf(path_type,256,"tasks/%lu/cmd/type",task_id);
	read_uint16_be(path_type, &type);

	if(type == 0x5349){
		snprintf(path_argv, 1024,"tasks/%lu/cmd/argv",task_id);

		read_uint32_be(path_argv,&argc);
		printf("argc read_command demon : %u\n", argc);

		fd_argc = open(path_argv, O_RDONLY);
		if(fd_argc<0){
			perror("open argc");
			exit(1);
		}

		lseek(fd_argc, sizeof(uint32_t),SEEK_CUR); //pour ignorer argc
		cmd->argc = argc;

		cmd->argv = malloc(cmd->argc*sizeof(argv_type));

		if(!cmd->argv){
		    perror("malloc argv");
		    exit(1);
		}

		for(size_t i = 0; i<cmd->argc;i++){ //on parcourt les arguments(entier + string), l'entier c'est le nb de char du string
			read(fd_argc, &cmd->argv[i].str_size, sizeof(uint32_t));
			cmd->argv[i].str_size = be32toh(cmd->argv[i].str_size);

			cmd->argv[i].str = malloc(sizeof(uint8_t)*cmd->argv[i].str_size); //on alloue de la memeoire pour le string
			printf("size read_command demon : %u i : %d",cmd->argv[i].str_size,i);

			for(size_t j = 0; j<cmd->argv[i].str_size; j++){ //parcours du string à la position i
				read(fd_argc, &cmd->argv[i].str[j], sizeof(uint8_t)); //on lit chaque char à la posiiton j du string
			}
			printf("str read_command demon : %.*s\n",cmd->argv[i].str_size,cmd->argv[i].str);
		}
	}
	cmd->type = type;
	return cmd;
}


//fonction pour lire le fichier timing
timing_type read_timing(uint64_t task_id){
	char path[100]; //pour sotcker le chemin du fichier
	int fd; //descripteur pour le fichier timing
	uint64_t min=0;
	uint32_t hrs=0;
	uint8_t days=0;
	
	sprintf(path,"tasks/%lu/timing",task_id);//chemin
	fd = open(path, O_RDONLY); 
	if(fd<0){
		perror("open");
		exit(1);
	}

	//lecture minutes sur 8 octets
	if(read(fd,&min,sizeof(uint64_t)) != sizeof(uint64_t)){
		close(fd);
		perror("read minutes");
		exit(1);
	}
	//lecture heures sur 4 octets
	if(read(fd,&hrs,sizeof(uint32_t)) != sizeof(uint32_t)){
		close(fd);
		perror("read hours");
		exit(1);
	}
	//lecture jours sur 1 octet
	if(read(fd,&days,sizeof(uint8_t))!=sizeof(uint8_t)){
		perror("read days");
		exit(1);
	}

	close(fd);

	timing_type res;
	res.minutes = be64toh(min);
	res.hours = be32toh(hrs);
	res.daysofweek = days;

	return res;
}

//fonction pour lire les fichiers times-exitcodes
int read_times_exitcodes(uint64_t task_id){
	char path[100];
	int fd; //descripteur pour le fichier times-exitcodes
	sprintf(path, "tasks/%lu/times-exitcodes",task_id);

	fd = open(path,O_RDONLY);
	if(fd<0){
		printf("tâche jamais exécutée\n");
		return -1;
	}

	//récupérer taille fichier
	struct stat st;
	fstat(fd,&st);
	off_t size=st.st_size;

	printf("taille du fichier %lu\n",size);

	//calculer le nombre d'exécutions (10 octets par exécutrion)
	int count = size/10;
	printf("nb d'exécutions détectées : %d\n",count);

	if(count==0){
		close(fd);
		return -1;
	}
    char *dates=malloc(count*64);
	int pos_dates=0;
	if(!dates){
		perror("malloc date");
		close(fd);
		return -1;
	}
	//lecture chaque exécution
	for(int i =0; i<count; i++){
		int64_t time_bigendian; //lire le champ TIME
		uint16_t exitcode_bigendian; //lire le champ EXITCODE

		//lecture des octets correspondant à chaque champ
		if(read(fd,&time_bigendian,8) != 8){
			close(fd);
			free(dates);
			return -1;
		}

		if(read(fd,&exitcode_bigendian, 2) !=2){
			close(fd);
			free(dates);
			return -1;
		}

		//conversions
		int64_t time = be64toh(time_bigendian);
		uint16_t exitcode = be16toh(exitcode_bigendian);

		//conversion en date lisible
        if(time>0){
            char* date =ctime((time_t*)&time);
            if(date){
				size_t len= strlen(date);
            	if(len > 0 && date[len-1] == '\n') date[len-1] = '\0';

                // Construire la ligne à envoyer
               pos_dates += snprintf(dates+pos_dates, count*64 - pos_dates, "date : %s | %s\n", date, exitcode==0xFFFF ? "erreur" : "sortie");
            }
        }

		if(exitcode == 0xFFFF){
			printf("erreur\n");
		}else{
			printf("sortie\n");
		}
	}
	if(pipes){
	    send_reply(pipes, 0x4f4b /*OK*/, dates, pos_dates);
    }
	free(dates);
	close(fd);

	return 0;
}

int read_text_file(const char *path, char *buf, size_t size){
	int fd = open(path, O_RDONLY);	
	if(fd < 0){
		return -1;
	}	

	ssize_t r = read(fd, buf, size -1);
	close(fd);
	if(r < 0){
		return -1;
	}
	buf[r] = '\0'; //fin de la chaîne

	if(r > 0 && buf[r - 1] == '\n'){
		buf[r - 1] = '\0'; //supprimer le saut de ligne final
	}
	return 0;
}

void list(void){
	DIR *dirp;
	struct dirent *entry; //stocker entrées du répertoire
	char **tab_id = NULL; //tab pour les noms des réportoires
	uint32_t count = 0; //nb d'id dans le répertoire

	dirp = opendir("tasks");

	if(dirp == NULL){
		const char *err="impossiblme d'ouvrir tasks";
		perror("opendir");
		send_reply(pipes,0x4552 /*ER*/,(void*)err, strlen(err));
		return;
	}

	//parcours de tasks
	while ((entry=readdir(dirp))){
    	if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0){
    		continue;
    	}

    	if(is_number(entry->d_name)){ //vérifie si le nom est un nombre
    		char **tmp = realloc(tab_id,sizeof(char*) * (count+1)); //ajout de l'id au tab
    		if(!tmp){
    			perror("realloc");
				//on libère l'espace
				for(size_t j=0;j<count;j++) free(tab_id[j]);
				free(tab_id);
    			closedir(dirp);
    			return;
    		}
			tab_id = tmp;
    		tab_id[count] = strdup(entry->d_name); //copie du nom de l'id dans le tab

    		count++;
    	}
    }

    closedir(dirp);

    if(count ==0){
    	const char *msg="Aucune tâche trouvée";
		send_reply(pipes, 0x4f4b /*OK*/, (void*)msg, strlen(msg));
    	return;
    }

	//trier les id
    qsort(tab_id,count,sizeof(char*), comparer_string);
    
	size_t pos = 0;

	uint16_t tmp = htobe16((uint16_t)0x4f4b);
	write(pipes->reply_fd, &tmp, sizeof(uint16_t)); //écriture OK
	//printf("anstype : %x\n", be16toh(tmp));
	
	uint32_t tmp_count = htobe32((uint32_t)count);
	write(pipes->reply_fd, &tmp_count, sizeof(uint32_t)); //écriture nb de tasks
	//printf("nombre de tasks %d\n",count);
	//pour chaque id on lit les fichiers minute, hour, day et on construit la chaîne à envoyer
	struct command2 *tmp_cmd;
	tmp_cmd->argc =1;
	tmp_cmd->type = 0x5349;
	tmp_cmd->argv = malloc(tmp_cmd->argc*sizeof(argv_type));
	tmp_cmd->argv[0].str_size = 4;
	tmp_cmd->argv[0].str = "echo";
    for(size_t i = 0;i<count; i++){
    	char path[256]; //pour stocker le chemin des fichiers
		snprintf(path,sizeof(path), "%s",tab_id[i]);

		timing_type res_timing = read_timing((uint64_t)strtoull(tab_id[i], NULL, 10));
		
		struct command2* cmd = read_command((uint64_t)strtoull(tab_id[i], NULL, 10));
		if(cmd->type != 0x5349){
			cmd = tmp_cmd;
		}

		//on remplit le tube de réponse à la main
		uint64_t tmp_id = htobe64((uint64_t)strtoull(tab_id[i], NULL, 10));
		write(pipes->reply_fd, &tmp_id, sizeof(uint64_t)); //écriture task_id
		//printf("task_id démon : %s apres converstion : %d\n", tab_id[i], be64toh(tmp_id));

		uint64_t tmp_minutes = htobe64(res_timing.minutes);
		write(pipes->reply_fd,&tmp_minutes , sizeof(uint64_t)); //écriture minutes
		//printf("write minutes : %d\n", res_timing.minutes);
		//printf("MINUTES 0x%016" PRIX64 "\n", res_timing.minutes);

		uint32_t tmp_hours = htobe32(res_timing.hours);
		write(pipes->reply_fd, &tmp_hours, sizeof(uint32_t)); //écrirue heures

		write(pipes->reply_fd, &res_timing.daysofweek, sizeof(uint8_t)); //écritue jour de la semaine
		if(cmd->type == 0x5349){
			uint16_t tmp_type = htobe16(cmd->type);
			write(pipes->reply_fd, &tmp_type, sizeof(uint16_t)); //écriture type
			//printf("type démon 0x%04" PRIX16 "\n", be16toh(tmp_type));

			uint32_t tmp_argc = htobe32(cmd->argc);
			write(pipes->reply_fd, &tmp_argc, sizeof(uint32_t)); //écriture nombre d'arguments
			//printf("argc demon : %u\n", be32toh(tmp_argc));
			for(size_t i = 0; i<cmd->argc; i++){
				uint32_t tmp_str_size = htobe32(cmd->argv[i].str_size);
				write(pipes->reply_fd, &tmp_str_size, sizeof(uint32_t)); //écriture le string
				//printf("size demon : %u\n", be32toh(tmp_str_size));
				write(pipes->reply_fd, cmd->argv[i].str, sizeof(uint8_t)*cmd->argv[i].str_size);
				//printf("str demon : %.*s\n",cmd->argv[i].str_size,cmd->argv[i].str);
			}
		}

		//pos += snprintf(buffer + pos, bufsize - pos, "%s: %s %s %s %s\n", tab_id[i],minute,hour,day,cmd);
		//free(tab_id[i]);
	}
	free(tab_id);
	//buffer[pos] = '\0';
	//printf("buffer : %s taille buffer : %u\n",buffer,pos);
	//send_reply(pipes, 0x4f4b /*OK*/, buffer, (size_t)pos);
	//free(buffer);
}


void create(void){
	printf("CREATE\n");
}

void combine(void){
	printf("COMBINE\n");
}

void remove_task(uint64_t task_id){
	//printf("Suppression de la tâche\n", task_id);
	printf("REMOVE_TASK\n");
}

void times_exitcodes(uint64_t task_id){
	printf("TIMES_EXITCODES\n");
	read_times_exitcodes(task_id);
}

void print_stdout(uint64_t task_id){
	printf("STDOUT\n");
	char path[128]; 
	sprintf(path,"tasks/%lu/stdout", task_id); //on met dans path le chemin du fichier stdout de la tâche
	
	int fd = open(path, O_RDONLY); //descripteur pour le fichier stdout
	if(fd < 0){
		const char *err="Erreur lors de l'ouverture du fichier\n";
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		return; 
	}

	//Lire la taille du fichier
	off_t size = lseek(fd,0,SEEK_END);
	lseek(fd,0,SEEK_SET);//on remet le curseur au début du fichier

	if(size == 0){
		const char *err="Erreur : le fichier est vide\n";
		close(fd);
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		return; 
	}

	//Lire le contenu du fichier
	char *buffer = malloc(size + 1);
	if(buffer == NULL){
		printf("Erreur d'allocation mémoire\n");
		close(fd);
		return; 
	}

	read(fd, buffer, size); 
	buffer[size] = '\0'; //pour ajoueter un caractère de fin de chaîne 
	send_reply(pipes, 0x4F4B /*OK*/, buffer, size);
	free(buffer); 
	close(fd); 

}

void print_stderr(uint64_t task_id){
	printf("STDERR\n");
	char path[100]; 
	sprintf(path,"tasks/%lu/stderr", task_id); //on met dans path le chemin du fichier stdout de la tâche
	
	int fd = open(path, O_RDONLY); //descripteur pour le fichier stderr
	if(fd < 0){
		const char *err="Erreur lors de l'ouverture du fichier \n";
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		return; 
	}

	//Lire la taille du fichier
	off_t size = lseek(fd,0,SEEK_END);
	lseek(fd,0,SEEK_SET);//on remet le curseur au début du fichier

	if(size == 0){
		const char *err="Erreur : le fichier est vide\n";
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		close(fd);
		return; 
	}

	//Lire le contenu du fichier
	char *buffer = malloc(size + 1);
	if(buffer == NULL){
		const char *err="Erreur d'allocation mémoire\n";
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		close(fd);
		return; 
	}

	size_t n=read(fd, buffer, size);
	if(n == 0){
		const char *err="Erreur de lecture du file\n";
		send_reply(pipes, 0x4552 /*ER*/, (void*)err, strlen(err));
		free(buffer);
		close(fd);
		return; 
	}
	buffer[size] = '\0'; //pour ajoueter un caractère de fin de chaîne 
	send_reply(pipes, 0x4F4B /*OK*/, buffer, size);//on affiche le contenu du fichier
	free(buffer); 
	close(fd);

}

void terminate(void){
	send_reply(pipes, 0x4F4B /*OK*/, NULL, 0);
	free_pipes(pipes);
	exit(0);
}

void execute(uint16_t opcode, uint64_t task_id){
	//on appelle la bonne fonction selon la requête de tadmor
	switch(opcode){
			case 0x4c53://('LS') : LIST -- lister toutes les tâches
				list();
				break;
			case 0x4352://('CR') : CREATE -- créer une nouvelle tâche simple
				create();
				break;
			case 0x4342://('CB') : COMBINE -- créer une nouvelle tâche par combinaison de tâches préexistantes
				combine();
				break;
			case 0x524d://('RM') : REMOVE -- supprimer une tâche
				remove_task(task_id);
				break;
			case 0x5458://('TX') : TIMES_EXITCODES -- lister l'heure d'exécution et la valeur de retour de toutes les exécutions précédentes d'une tâche
				times_exitcodes(task_id);
				break;
			case 0x534f://('SO') : STDOUT -- afficher la sortie standard de la dernière exécution complète d'une tâche
				print_stdout(task_id);
				break;
			case 0x5345://('SE') : STDERR -- afficher la sortie erreur standard de la dernière exécution complète d'une tâche
				print_stderr(task_id);
				break;
			case 0x4b49://('TM') : TERMINATE -- terminer le démon
				terminate();
				break;
			default:
				//printf("Requête invalide\n");
				if (pipes) {
					const char *err = "Requête invalide\n";
				    printf("opcode: 0x%04X\n", opcode);

					send_reply(pipes, 0x4552, err, strlen(err));
				}
				break;
		}
}

int main(int argc, char *argv[]){
	int opt; 
	while((opt = getopt(argc, argv, "r:")) != -1){  
		if(opt == 'r'){ //r : répertoire d'exécution
			run_dir = strdup(optarg);
		}
	}
	//char *pipes_dir = default_dir();
	//printf("chemin pipes: %s\n", pipes_dir);
	//initialiser la communication
	//pipes = init_pipes("./pipes");
	char pipe_path[256];
	if(run_dir){
		snprintf(pipe_path, sizeof(pipe_path), "%s/pipes", run_dir);
	}else{
		snprintf(pipe_path, sizeof(pipe_path), "%s", default_dir());
	}

	pipes = init_pipes(pipe_path);

	if(!pipes){
		fprintf(stderr, "Erreur init pipes\n");
		exit(EXIT_FAILURE);
	}


	//chargement toutes les taches de l'arborescence
	load_all_tasks(); //ça récupère tasks[] et nb_tasks
	printf("tâches chargées : %zu\n", tasks_count);

	//list();

	printf("DÉMON LANCÉ\n");
	while(1){ //le démon ne s'arrête jamais sauf si on lui demande	
		cooldown();
		time_t now = time(NULL);
		struct tm *current = localtime(&now);
		request_t request;
		int r = read_request(pipes, &request); //lecture requête depuis le tube de requêtes

		if(r == 1){
			execute(request.opcode, request.task_id); //exécution de la requête
		}

		
		//pour chaque task chargée
		for(size_t i=0; i<tasks_count; i++){
			if(to_run_or_not_to_run(&tasks[i], current)){ //vérifie si la task doit s'exécuter
				//si oui on l'exécute
				pid_t pid = fork();
				if(pid==0){//l'enfant exécute la tache tandis que le parent continue la boucle
					uint16_t res = run_task(&tasks[i]);
					_exit(res);
				}
				
			}
		}
	}
	return 0;
}
