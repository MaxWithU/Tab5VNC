#pragma once
#include <stdint.h>
static uint16_t keysym(uint8_t k,int shift){
    if(k>=4 && k<=29)return (shift?'A':'a')+k-4;
    if(k>=30 && k<=39)return (shift?"!@#$%^&*()":"1234567890")[k-30];
    if(k>=45 && k<=56)return (shift?"_+{}|~:\"~<>?":"-=[]\\#;'`,./")[k-45];
    if(k>=58 && k<=69)return 0xffbe + k-58;
    if(k>=89 && k<=97)return '1'+k-89;
    switch(k){
    case 40:case 88:return 0xff0d;
    case 41:return 0xff1b;
    case 42:return 0xff08;
    case 43:return 0xff09;
    case 44:return ' ';
    case 57:return 0xffe5;
    case 73:return 0xff63;
    case 74:return 0xff50;
    case 75:return 0xff55;
    case 76:return 0xffff;
    case 77:return 0xff57;
    case 78:return 0xff56;
    case 79:return 0xff53;
    case 80:return 0xff51;
    case 81:return 0xff54;
    case 82:return 0xff52;
    case 98:return '0';
    case 99:return '.';
    default:return 0;
    }
}
