#include "cplcy.h"

void InitCplcy(CPLCY* pcplcy, CM* pcm)
{
	pcplcy->pcm = pcm;
}

int FActiveCplcy(CPLCY* pcplcy)
{
	return pcplcy && pcplcy->pcm && pcplcy->pcm->ccpr > 0 &&
		pcplcy->pcm->acpr[0].pcplcy == pcplcy;
}