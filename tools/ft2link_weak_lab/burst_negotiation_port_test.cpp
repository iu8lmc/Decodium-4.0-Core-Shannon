#include "lib/ft2link/FT2LinkHandshake.hpp"
#include <cassert>
#include <iostream>
using namespace decodium::ft2link;
int main(){
 for(bool callerSupported:{false,true})for(bool answererSupported:{false,true}){
  LinkCapabilities caller,answerer;caller.supportsAdaptiveBurst=callerSupported;answerer.supportsAdaptiveBurst=answererSupported;
  Frame hello=makeHelloFrame(123,caller);LinkCapabilities parsed{};assert(parseHelloFrame(hello,&parsed));assert(parsed.supportsAdaptiveBurst==callerSupported);
  Frame ack{};NegotiatedLink result{};assert(answerHelloFrame(hello,answerer,&ack,&result));
  bool expected=callerSupported&&answererSupported;assert(result.adaptiveBurst==expected);
  LinkCapabilities received{};NegotiatedLink chosen{};assert(parseHelloAckFrame(ack,&received,&chosen));
  assert(chosen.accepted&&chosen.adaptiveBurst==expected);assert(received.supportsAdaptiveBurst==expected);
  std::cout<<callerSupported<<' '<<answererSupported<<" -> "<<chosen.adaptiveBurst<<'\n';
 }
}
