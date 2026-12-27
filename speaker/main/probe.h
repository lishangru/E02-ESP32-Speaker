#include "lwip/sockets.h"
// Local USB diagnostics exercise the actual HTTP server, including authentication.
extern "C" void remote_probe(char test) {
    int fd=socket(AF_INET,SOCK_STREAM,0);
    if(fd<0)return;
    sockaddr_in ip{};ip.sin_family=AF_INET;ip.sin_port=htons(80);ip.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    timeval timeout={2,0};
    setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));
    if(connect(fd,(sockaddr*)&ip,sizeof(ip))!=0){close(fd);ESP_LOGW(TAG,"HTTP loopback not ready");return;}
    const char *post=nullptr;
    switch(test){
        case '@':post=R"({"op":"source_bt"})";break;
        case '#':post=R"({"op":"source_fm"})";break;
        case '$':post=R"({"op":"volume","value":32})";break;
        case '%':post=R"({"op":"fm_tune","value":937})";break;
    }
    char request[300];
    snprintf(request,sizeof request,"%s /api/%s HTTP/1.0\r\nHost: localhost\r\nX-Speaker-Key: %s\r\nContent-Type: application/json\r\nContent-Length: %d\r\nConnection: close\r\n\r\n%s",
        post?"POST":"GET",post?"command":"state",test=='!'?"":PASSWORD,post?(int)strlen(post):0,post?post:"");
    if(send(fd,request,strlen(request),0)>0){
        char *buf=(char*)calloc(2048,1);
        if(buf){
            int n=0,k;
            while(n<2047&&(k=recv(fd,buf+n,2047-n,0))>0)n+=k;
            char *body=strstr(buf,"\r\n\r\n");
            ESP_LOGI(TAG,"HTTP %.15s %s",buf,body?body+4:"");
            free(buf);
        }
    }
    close(fd);
}
