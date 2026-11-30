#include <Arduino.h>

#include "sequencer.h"

#include "BLEEP_DRUM_gpio.h"



int cvSequenceA[]={255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255};
int cvSequenceB[]={255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255};
int cvSequenceC[]={255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255};
int cvSequenceD[]={255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255};
bool triggerSequenceA[]={1,0,0,0,1,0,0,0,1,0,0,0,1,0,0,0};
bool triggerSequenceB[]={0,0,0,0,1,0,0,0,0,0,0,0,1,0,0,0};
bool triggerSequenceC[]={0,0,1,0,0,0,1,0,0,0,1,0,0,0,1,0};
bool triggerSequenceD[]={1,0,0,0,0,0,1,0,0,0,1,0,0,0,0,0};
int step=0;
void saveStepGate(byte chan){
	if (mode)
	{
			switch(chan){
		case 0:
			triggerSequenceA[step]=1;
		break;
		case 1:
			triggerSequenceB[step]=1;
		break;
		case 2:
			triggerSequenceC[step]=1;
		break;
		case 3:
			triggerSequenceD[step]=1;
		break;


	}
	}

	
	// triggerSequence[step]=!triggerSequence[step];

}
void saveStepCv(byte chan){
	if (mode && recmode)
	{
		switch(chan){
			case 0:
				cvSequenceA[step]=cvValues1;
			break;
			case 1:
				cvSequenceB[step]=cvValues2;
			break;
			case 2:
				cvSequenceC[step]=cvValues3;
			break;
			case 3:
				cvSequenceD[step]=cvValues4;
			break;


		}
	}
	
	// triggerSequence[step]=!triggerSequence[step];

}

void clear(byte s){
		cvSequenceA[s]=cvValues1;
		cvSequenceB[s]=cvValues2;
		cvSequenceC[s]=cvValues3;
		cvSequenceD[s]=cvValues4;
		triggerSequenceA[s]=0;
		triggerSequenceB[s]=0;
		triggerSequenceC[s]=0;
		triggerSequenceD[s]=0;

}