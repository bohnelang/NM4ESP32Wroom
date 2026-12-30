#include "stratum_job.h"
#include "esp_random.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mbedtls/sha256.h"
#define MAX_COINBASE_BYTES 512
static int hv(char c){if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;if(c>='A'&&c<='F')return c-'A'+10;return -1;}
static bool dec(const char*s,uint8_t*out,size_t n){if(!s||strlen(s)!=2*n)return false;for(size_t i=0;i<n;i++){int a=hv(s[2*i]),b=hv(s[2*i+1]);if(a<0||b<0)return false;out[i]=(a<<4)|b;}return true;}
static bool append(uint8_t*d,size_t*u,const char*s){size_t n=strlen(s);if(n&1||*u+n/2>MAX_COINBASE_BYTES)return false;for(size_t i=0;i<n;i+=2){int a=hv(s[i]),b=hv(s[i+1]);if(a<0||b<0)return false;d[(*u)++]=(a<<4)|b;}return true;}
static void le32(uint8_t*p,uint32_t v){p[0]=v;p[1]=v>>8;p[2]=v>>16;p[3]=v>>24;}
static bool hex32(const cJSON*j,uint32_t*v){if(!cJSON_IsString(j)||strlen(j->valuestring)!=8)return false;char*e;unsigned long x=strtoul(j->valuestring,&e,16);if(*e)return false;*v=x;return true;}
static bool dsha(const uint8_t*d,size_t n,uint8_t o[32]){uint8_t t[32];return mbedtls_sha256(d,n,t,0)==0&&mbedtls_sha256(t,32,o,0)==0;}
static bool target_bits(uint32_t bits,uint8_t out[32]){
 uint8_t be[32]={0}; unsigned e=bits>>24; uint32_t m=bits&0x007fffff;
 if((bits&0x00800000)||m==0||e==0||e>34)return false;
 if(e<=3){m>>=8*(3-e);be[29]=(uint8_t)(m>>16);be[30]=(uint8_t)(m>>8);be[31]=(uint8_t)m;}
 else {
   unsigned shift=e-3;
   uint8_t bytes[3]={(uint8_t)(m>>16),(uint8_t)(m>>8),(uint8_t)m};
   for(unsigned k=0;k<3;k++){
     if(!bytes[k])continue;
     int pos=31-(int)(shift+2-k);
     if(pos<0)return false;
     be[pos]=bytes[k];
   }
 }
 for(int i=0;i<32;i++)out[i]=be[31-i];
 return true;
}
esp_err_t stratum_job_build(const cJSON*p,const char*en1,size_t en2n,double diff,mining_job_t*j,char*jid,size_t jidcap,char*en2hex,size_t en2cap,char nt[9]){
 if(!cJSON_IsArray(p)||!en1||!j||!jid||!jidcap||!en2hex||!nt||!isfinite(diff)||diff<=0||en2n==0||en2n>8||en2cap<2*en2n+1)return ESP_ERR_INVALID_ARG;
 const cJSON*id=cJSON_GetArrayItem(p,0),*prev=cJSON_GetArrayItem(p,1),*c1=cJSON_GetArrayItem(p,2),*c2=cJSON_GetArrayItem(p,3),*branches=cJSON_GetArrayItem(p,4),*ver=cJSON_GetArrayItem(p,5),*bitsj=cJSON_GetArrayItem(p,6),*timej=cJSON_GetArrayItem(p,7);
 uint32_t version,bits,time;if(!cJSON_IsString(id)||!cJSON_IsString(prev)||strlen(prev->valuestring)!=64||!cJSON_IsString(c1)||!cJSON_IsString(c2)||!cJSON_IsArray(branches)||!hex32(ver,&version)||!hex32(bitsj,&bits)||!hex32(timej,&time))return ESP_ERR_INVALID_ARG;
 uint8_t cb[MAX_COINBASE_BYTES],hash[32],pair[64],prevb[32];size_t used=0;size_t en1n=strlen(en1);
 if(en1n&1||en1n>64||!append(cb,&used,c1->valuestring)||!append(cb,&used,en1))return ESP_ERR_INVALID_SIZE;
 uint8_t en2[8];uint32_t rnd[2]={esp_random(),esp_random()};static const char hx[]="0123456789abcdef";
 for(size_t i=0;i<en2n;i++){en2[i]=(uint8_t)(rnd[i/4]>>(8*(i%4)));en2hex[2*i]=hx[en2[i]>>4];en2hex[2*i+1]=hx[en2[i]&15];}en2hex[2*en2n]=0;
 if(used+en2n>sizeof(cb))return ESP_ERR_INVALID_SIZE;memcpy(cb+used,en2,en2n);used+=en2n;
 if(!append(cb,&used,c2->valuestring)||!dsha(cb,used,hash))return ESP_ERR_INVALID_SIZE;
 cJSON*br;cJSON_ArrayForEach(br,branches){if(!cJSON_IsString(br)||!dec(br->valuestring,pair+32,32))return ESP_ERR_INVALID_ARG;memcpy(pair,hash,32);if(!dsha(pair,64,hash))return ESP_FAIL;}
 if(!dec(prev->valuestring,prevb,32))return ESP_ERR_INVALID_ARG;
 memset(j,0,sizeof(*j));le32(j->header,version);
 for(int i=0;i<32;i+=4){j->header[4+i]=prevb[i+3];j->header[5+i]=prevb[i+2];j->header[6+i]=prevb[i+1];j->header[7+i]=prevb[i];}
 for(int i=0;i<32;i++)j->header[36+i]=hash[31-i];le32(j->header+68,time);le32(j->header+72,bits);if(!target_bits(bits,j->block_target))return ESP_ERR_INVALID_ARG;
 esp_err_t e=mining_target_from_difficulty(diff,j->share_target);if(e!=ESP_OK)return e;
 j->first_nonce=esp_random();j->nonce_stride=1;
 if(strlen(id->valuestring)+1>jidcap)return ESP_ERR_INVALID_SIZE;strcpy(jid,id->valuestring);snprintf(nt,9,"%08x",time);
 strlcpy(j->pool_job_id,jid,sizeof(j->pool_job_id));
 strlcpy(j->extra_nonce2_hex,en2hex,sizeof(j->extra_nonce2_hex));
 strlcpy(j->ntime_hex,nt,sizeof(j->ntime_hex));
 strlcpy(j->version_bits_hex,"00000000",sizeof(j->version_bits_hex));
 return ESP_OK;
}
