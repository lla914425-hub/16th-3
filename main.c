#include "init.h"
#include "led.h"
#include "key.h"
#include "seg.h"
#include "ultrasound.h"
#include "iic.h"
#include "onewire.h"
#include "ds1302.h"

idata unsigned long int uwTick = 0;
idata unsigned char seg_pos;
pdata unsigned char ucLed[8] = {0,0,0,0,0,0,0,0};
pdata unsigned char seg_buf[8] = {10,10,10,10,10,10,10,10};
idata unsigned char key_val,key_old,key_down,key_up;
/*---16th模拟3---*/
idata unsigned int ad_val_10x = 0;
idata unsigned int rh_val = 0;//湿度值
idata unsigned char seg_disp_mode = 0;//0-湿度 1-参数 2-时间
idata unsigned char para_rh = 50;
idata unsigned char para_rh_set = 50;//湿度参数
idata unsigned int time_val = 3;//时间间隔
idata bit key_start = 0;//1-启动
idata bit relay_on = 0;//继电器
idata unsigned long int tick_relay = 0;//继电器计时器
idata bit relay_lock = 0;
idata bit relay_inited = 0;//继电器初始化

void get_rh()
{
	unsigned char temp = AD_read(0x43);
	static bit last_state = 0;
	bit now_state = 0;
	ad_val_10x = (unsigned int)temp*50/255;
	//湿度转换
	if(ad_val_10x <= 10){
		rh_val = 10;
	} else if(ad_val_10x >= 40){
		rh_val = 90;
	} else {
		rh_val = 10 + 80*(ad_val_10x - 10)/30;
	}
	//初始化
	now_state = (rh_val < para_rh);
	if(relay_inited == 0){
		relay_inited = 1;
		last_state = now_state;
		return;
	}
	//继电器控制
	if(key_start == 0){//停止状态
		relay_on = 0;
		relay_lock = 0;
		// 【关键修改】：停止时，强制让历史状态为0
		// 这样一旦启动，如果满足条件，就会形成 0->1 的上升沿
		last_state = 0;
		return;
	}
	//继电器开启状态(边沿检测)
	if(last_state == 0 && now_state == 1){
		tick_relay = uwTick;
		relay_lock = 1;
		relay_on = 1;
	}
	
	if(relay_lock == 1 && (uwTick - tick_relay >= time_val*1000)){
		relay_lock = 0;
		relay_on = 0;
	}
	
	last_state = now_state;
}

void key_proc()
{
	key_val = key_read();
	key_down = key_val & (key_val ^ key_old);
	key_up = ~key_val & (key_val ^ key_old);
	key_old = key_val;
	
	switch(key_down)
	{
		case 4:
		{
			unsigned char next = (seg_disp_mode + 1) % 3;
			if(next == 2 && seg_disp_mode != 2){
				para_rh = para_rh_set;
			}
			if(next == 1 && seg_disp_mode != 1){
				para_rh_set = para_rh;
			}
			seg_disp_mode = next;
		}
		break;
		case 5:
			key_start ^= 1;
		break;
		case 8:
			if(seg_disp_mode == 1){
				para_rh_set -= 5;
				if(para_rh_set < 30){
					para_rh_set = 90;
				}
			} else if(seg_disp_mode == 2){
				time_val--;
				if(time_val < 1){
					time_val = 10;
				}
			}
		break;
		case 9:
			if(seg_disp_mode == 1){
				para_rh_set += 5;
				if(para_rh_set > 90){
					para_rh_set = 30;
				}
			} else if(seg_disp_mode == 2){
				time_val++;
				if(time_val > 10){
					time_val = 1;
				}
			}
		break;
	}
}

void seg_proc()
{
	unsigned char i = 0;
	switch(seg_disp_mode)
	{
		case 0:
			seg_buf[0] = 12;
			for(i = 1;i <= 5;i++) seg_buf[i] = 10;
			seg_buf[6] = (rh_val/10==0)?10:rh_val/10;
			seg_buf[7] = rh_val%10;
		break;
		case 1:
			seg_buf[0] = 13;
			for(i = 1;i <= 5;i++) seg_buf[i] = 10;
			seg_buf[6] = (para_rh_set/10==0)?10:para_rh_set/10;
			seg_buf[7] = para_rh_set%10;
		break;
		case 2:
			seg_buf[0] = 14;
			for(i = 1;i <= 5;i++) seg_buf[i] = 10;
			seg_buf[6] = (time_val/10==0)?10:time_val/10;
			seg_buf[7] = time_val%10;
		break;
	}
}

void led_proc()
{
	unsigned char i = 0;
	for(i = 0;i <= 2;i++){
		ucLed[i] = (i == seg_disp_mode);
	}
	ucLed[7] = (key_start == 1);
	relay(relay_on);
	led_disp(ucLed);
}

void Timer1_Isr(void) interrupt 3
{
	uwTick++;
	seg_pos = (seg_pos + 1) % 8;
	if(seg_buf[seg_pos] > 20)
		seg_disp(seg_pos,seg_buf[seg_pos] - ',',1);
	else
		seg_disp(seg_pos,seg_buf[seg_pos],0);
	
}


void Timer1_Init(void)		//1毫秒@12.000MHz
{
	AUXR &= 0xBF;			//定时器时钟12T模式
	TMOD &= 0x0F;			//设置定时器模式
	TL1 = 0x18;				//设置定时初始值
	TH1 = 0xFC;				//设置定时初始值
	TF1 = 0;				//清除TF1标志
	TR1 = 1;				//定时器1开始计时
	ET1 = 1;				//使能定时器1中断
	EA = 1;
}

typedef struct{
	void (*task_func)(void);
	unsigned long int rate_ms;
	unsigned long int last_ms;
} task_t;

idata unsigned char task_num;

pdata task_t scheduler_task[] = 
{
	{led_proc,1,0},
	{key_proc,10,0},
	{seg_proc,20,0},
	{get_rh,100,0},
};

void scheduler_init()
{
	task_num = sizeof(scheduler_task)/sizeof(task_t);
}

void scheduler_run()
{
	unsigned char i;
	for(i = 0;i < task_num;i++)
	{
		unsigned long int now_time = uwTick;
		if(now_time >= scheduler_task[i].rate_ms + scheduler_task[i].last_ms){
			scheduler_task[i].last_ms = now_time;
			scheduler_task[i].task_func();
		}
	}
}


void main()
{
	system_init();
	Timer1_Init();
	scheduler_init();
	while(1)
	{
		scheduler_run();
	}
}
