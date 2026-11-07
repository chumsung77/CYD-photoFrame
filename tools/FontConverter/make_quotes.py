#!/usr/bin/env python3
"""Makes quotes.txt with about 10000 entries.

    python make_quotes.py  my_quotes.txt  [total]

my_quotes.txt = your own list (one entry per line, "text | who"; # lines and duplicates are ignored). Those lines are
repeated so that they make about 30 % of the result (otherwise 10000 generated lines would hide them: the frame
picks a line at random). The rest are short original lines in Korean and English put together from phrase lists
(comfort, encouragement, a little humour). They are NOT quotes of real people, so none has a name.
"""
import random, sys

random.seed(20261104)

KO_O = ["오늘 하루도", "지친 날에도", "마음이 무거운 날에도", "바쁜 하루 끝에도", "비 오는 날에도", "아침 햇살 속에서도",
        "조용한 저녁에도", "잘 풀리지 않는 날에도", "새로운 시작 앞에서도", "힘든 순간에도", "혼자인 것 같은 날에도",
        "걱정이 많은 밤에도", "느리게 흐르는 날에도", "작은 실수 뒤에도", "기운이 없는 날에도", "바람이 부는 날에도",
        "해야 할 일이 많아도", "아무도 몰라줄 때에도", "불안한 마음이 들어도", "평범한 하루에도", "피곤한 오후에도",
        "마음이 흔들리는 날에도", "생각이 많아지는 밤에도", "길이 보이지 않을 때에도", "누군가가 그리운 날에도",
        "겨울 바람이 차가워도", "눈이 내리는 날에도", "하늘이 흐린 날에도", "잠이 오지 않는 밤에도", "한숨이 나오는 순간에도"]
KO_M = ["당신은 이미 충분히 잘하고 있어요.", "잠시 쉬어가도 괜찮아요.", "작은 걸음은 언제나 앞으로 가는 걸음이에요.",
        "마음은 천천히 가라앉고 다시 맑아질 거예요.", "당신의 노력은 어디선가 꼭 빛나고 있어요.",
        "스스로를 조금만 더 다정하게 대해 주세요.", "모든 것이 완벽하지 않아도 괜찮아요.",
        "지금 이 순간도 소중한 하루의 일부예요.", "숨을 크게 쉬면 마음이 한결 가벼워져요.",
        "당신 곁에는 생각보다 많은 응원이 있어요.", "오늘의 수고는 내일의 힘이 될 거예요.",
        "느려도 멈추지 않으면 반드시 도착해요.", "당신은 존재만으로도 누군가에게 위로가 돼요.",
        "어제보다 한 뼘만 자라도 충분해요.", "따뜻한 차 한 잔이 마음을 달래 줄 거예요.",
        "괜찮지 않아도 괜찮다고 말해 주세요.", "좋은 일은 늘 조용히 다가오곤 해요.", "구름 뒤에는 언제나 햇살이 있어요.",
        "당신이 걸어온 길은 헛되지 않았어요.", "작은 기쁨 하나만 찾아도 오늘은 성공이에요.",
        "스스로를 믿는 마음이 가장 큰 힘이에요.", "실수는 배움의 다른 이름이에요.",
        "지금 흘린 땀방울이 훗날 큰 열매가 돼요.", "마음이 시키는 대로 잠깐 멈춰도 좋아요.",
        "당신의 웃음은 주변을 환하게 밝혀 줘요.", "완벽하지 않은 날도 당신의 소중한 하루예요.",
        "깊은 밤이 지나면 새벽은 반드시 와요.", "할 수 있는 만큼만 해도 충분해요.",
        "당신의 속도는 당신만의 아름다운 리듬이에요.", "작은 친절 하나가 하루를 바꿀 수 있어요.",
        "걱정의 대부분은 생각보다 작게 끝나요.", "한 가지만 끝내도 오늘은 잘 보낸 거예요.",
        "당신이 있어서 세상이 조금 더 따뜻해요.", "힘든 시간도 결국 지나가요.", "서두르지 않아도 꽃은 제때 피어요.",
        "마음의 소리에 귀를 기울여 보세요.", "당신은 생각보다 훨씬 단단한 사람이에요.",
        "쉬는 것도 앞으로 나아가는 방법이에요.", "좋아하는 노래 한 곡이 기분을 바꿔 줄 거예요.",
        "누구에게나 흐린 날은 있고, 그다음엔 맑은 날이 와요."]
KO_E = ["오늘도 수고 많았어요.", "편안한 시간 보내세요.", "따뜻한 하루 되세요.", "당신을 응원해요.", "천천히, 그래도 괜찮아요.",
        "잘하고 있어요.", "스스로를 칭찬해 주세요.", "내일은 더 좋은 날이 될 거예요.", "마음 편히 쉬어 가세요.",
        "당신의 하루에 행복이 가득하기를.", "지금 이대로도 충분해요.", "오늘의 당신, 참 멋져요.", "좋은 일이 곧 찾아올 거예요.",
        "힘내요, 당신은 혼자가 아니에요.", "따뜻한 마음을 잊지 마세요.", "고마운 하루였어요.", "웃으며 마무리해요.",
        "포근한 밤 되세요.", "활짝 웃는 하루 되세요.", "당신의 내일을 응원합니다.", "오늘도 감사해요.", "푹 쉬고 내일 다시 만나요.",
        "행복은 가까이에 있어요.", "한 걸음씩 가면 돼요.", "마음에 평안이 깃들기를 바라요."]

EN_O = ["On a heavy day,", "When the morning feels slow,", "Even after a small mistake,", "On a quiet evening,",
        "When nothing seems to go right,", "At the end of a busy day,", "When you feel alone,", "On a rainy afternoon,",
        "When worries keep you up at night,", "Before a brand new start,", "On an ordinary Tuesday,",
        "When your energy runs low,", "In a moment of doubt,", "When the to-do list is endless,",
        "On a day that feels too long,", "When the road is hard to see,", "On a cold winter morning,",
        "When you miss someone,", "After a tiring week,", "When the world feels loud,", "On a cloudy afternoon,",
        "When you are tired of trying,", "As the day slowly ends,", "When your heart is restless,",
        "On a day full of small problems,", "When everything feels uncertain,", "On a lazy Sunday,",
        "When the news is heavy,", "At the start of a new week,", "When you are not sure what comes next,"]
EN_M = ["remember that small steps still move you forward.", "you are allowed to rest.", "be kind to yourself.",
        "take a deep breath and let it go.", "your effort is quietly adding up.", "the clouds will pass.",
        "a little progress is still progress.", "you are stronger than this moment.", "tomorrow is a fresh page.",
        "rest is part of the work.", "you are allowed to go slowly.", "one good thing is enough for today.",
        "you have gotten through hard days before.", "be proud of how far you have come.", "do what you can and let that be enough.",
        "a warm drink and a quiet minute can help.", "you do not have to be perfect to be loved.",
        "someone is glad that you exist.", "kindness to yourself is never wasted.", "trust the pace you are on.",
        "even slow rivers reach the sea.", "good things often arrive quietly.", "light finds its way through small cracks.",
        "you are doing better than you think.", "all that matters right now is the next small step.",
        "it is fine to ask for help.", "your worth is not measured by your productivity.", "let today be gentle.",
        "this too shall pass, as hard days always do.", "listen to what your heart needs.", "step outside and feel the air for a moment.",
        "a smile, even a small one, changes the room.", "you are exactly where you need to begin.",
        "patience is a quiet kind of strength.", "courage can be as small as getting up again.",
        "think of one thing you are thankful for.", "gentle days make strong people.", "nothing is wasted that was done with care.",
        "every ending makes room for something new.", "you are more capable than yesterday told you."]
EN_E = ["You are doing better than you think.", "Be good to yourself today.", "Rest well tonight.", "You are not alone.",
        "Tomorrow is a new chance.", "Take your time.", "You matter more than you know.", "Keep going, gently.",
        "Today was enough.", "Smile a little.", "Breathe in, breathe out.", "Good things are on their way.",
        "Thank yourself for today.", "Wishing you a calm evening.", "Hold on to your warm heart.",
        "Cheering for you, always.", "Let your heart be light.", "One day at a time.", "You have got this.",
        "Peace be with your day.", "Believe in small beginnings.", "Look for something beautiful today.",
        "Sleep well, start fresh.", "A kind word starts with you.", "Make today a little brighter."]

EN_HS = ["My coffee", "Monday morning", "My phone battery", "My to-do list", "The weekend", "My cat", "My alarm clock",
         "The snooze button", "My plant", "The fridge at midnight", "My diet", "My Wi-Fi", "Tuesday", "My socks", "The last cookie"]
EN_HP = ["and I have a complicated relationship.", "never shows up when it is needed.", "deserves a vacation too.",
         "is smarter than it looks.", "knows too many of my secrets.", "has strong opinions about my schedule.",
         "is not ready for a conversation yet.", "should come with a warning label.", "works harder than I do.",
         "is the real boss of this house.", "is always faster than I am.", "pretends to be calm but is not.",
         "has a better social life than I do.", "will be fixed tomorrow, I promise.", "is exactly why I smile today."]
KO_HS = ["월요일은", "내 알람은", "냉장고는", "커피는", "다이어트는", "내 고양이는", "주말은", "휴대폰 배터리는", "내일의 나는",
         "오늘의 할 일은", "양말 한 짝은", "와이파이는", "마지막 남은 과자는", "화요일은", "내 화분은"]
KO_HP = ["항상 예고 없이 찾아오는 손님이에요.", "생각보다 훨씬 똑똑해요.", "내 비밀을 너무 많이 알고 있어요.",
         "어쩐지 나보다 바쁘게 살아요.", "휴가가 꼭 필요해 보여요.", "내일부터 시작하면 되는 일이에요.",
         "아무래도 이 집의 진짜 주인이에요.", "충전이 필요한 건 저도 마찬가지예요.", "필요할 때만 쏙 사라져요.",
         "오늘도 나를 웃게 만들어요.", "나보다 계획이 훨씬 철저해요.", "겉으론 차분하지만 속은 아니에요.",
         "내일 다시 이야기하자고 해요.", "경고 문구가 하나쯤 있어야 해요.", "나보다 사교성이 좋아요."]

def build(n_ko, n_en):
    out = []
    ko = set()
    while len(ko) < n_ko:
        ko.add("%s %s %s" % (random.choice(KO_O), random.choice(KO_M), random.choice(KO_E)))
    en = set()
    while len(en) < n_en:
        en.add("%s %s %s" % (random.choice(EN_O), random.choice(EN_M), random.choice(EN_E)))
    hum = ["%s %s" % (s, p) for s in EN_HS for p in EN_HP] + ["%s %s" % (s, p) for s in KO_HS for p in KO_HP]
    return sorted(ko), sorted(en), hum

def main():
    mine = sys.argv[1] if len(sys.argv) > 1 else None
    total = int(sys.argv[2]) if len(sys.argv) > 2 else 10000
    curated = []
    if mine:
        for ln in open(mine, encoding='utf-8-sig'):
            ln = ln.strip()
            if ln and not ln.startswith('#') and ln not in curated:
                curated.append(ln)
    rep = max(1, int(total * 0.30 / max(1, len(curated)))) if curated else 0
    hum_n = 450
    rest = total - rep * len(curated) - hum_n
    ko, en, hum = build(rest // 2, rest - rest // 2)
    random.shuffle(hum)
    lines = curated * rep + ko + en + hum[:hum_n]
    random.shuffle(lines)
    with open('quotes.txt', 'w', encoding='utf-8', newline='\n') as f:
        f.write('# Quotes: one line per entry. Lines starting with # are ignored. "text | who" shows the name on its own line.\n')
        f.write('# Save as UTF-8. Letters that are not in quotes.fnt are not drawn (make the font again with make_font.py).\n')
        f.write('\n'.join(lines) + '\n')
    print('quotes.txt: %d lines (%d of your own x %d, the rest generated)' % (len(lines), len(curated), rep))

main()
