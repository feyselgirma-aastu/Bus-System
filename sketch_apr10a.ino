#include <LiquidCrystal.h>

LiquidCrystal lcd(7,6,5,4,3,2);

int buzzer = 9;

// Simulated stations
String stations[] = {
  "Legahar",
  "Stifanos",
  "Betemengist",
  "AratKilo",
  "AmistKilo",
  "SidistKilo",
  "Sheromeda"
};

int totalStations = 7;
int currentStation = 0;

void setup() {
  Serial.begin(9600); // GPRS simulation
  lcd.begin(16,2);
  pinMode(buzzer, OUTPUT);
}

void loop() {

  // Simulate reaching a station
  String station = stations[currentStation];

  // Display on LCD
  lcd.clear();
  lcd.setCursor(0,0);
  lcd.print("Route: 31");
  lcd.setCursor(0,1);
  lcd.print(station);

  // Simulate speaker
  tone(buzzer, 1000);
  delay(500);
  noTone(buzzer);

  // Simulate GPRS sending (to server)
  Serial.print("GET /update?");
  Serial.print("bus_id=1");
  Serial.print("&route=31");
  Serial.print("&station=");
  Serial.println(station);

  Serial.println("-----");

  // Move to next station
  currentStation++;

  if(currentStation >= totalStations){
    currentStation = 0; // loop route
  }

  delay(5000); // wait 5 sec
}

