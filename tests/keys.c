#include "../main/keys.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    assert(keysym(4,0)=='a' && keysym(29,1)=='Z');
    assert(keysym(30,1)=='!' && keysym(39,0)=='0');
    assert(keysym(55,0)=='.' && keysym(56,1)=='?');
    assert(keysym(40,0)==0xff0d && keysym(42,0)==0xff08);
    assert(keysym(43,0)==0xff09 && keysym(80,0)==0xff51);
    assert(!keysym(0,0));
    puts("PASS Tab5 keyboard mapping");
}
