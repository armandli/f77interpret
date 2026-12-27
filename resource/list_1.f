C     LINKED LISTS AND A TREE in arrays: a pool of nodes with a list of
C     free ones, a binary tree that is walked with a stack, and words
C     counted in a text that is read from a file
      PROGRAM LISTS
      INTEGER POOL
      PARAMETER (POOL = 40)
      CHARACTER*10 WORD(POOL), NEXT*10, LINE*60
      INTEGER LEFT(POOL), RIGHT(POOL), COUNT(POOL), FREE, ROOT
      COMMON /TREE/ LEFT, RIGHT, COUNT, FREE, ROOT
      COMMON /TEXTS/ WORD
      INTEGER POS, TOTAL
      LOGICAL MORE
      DATA TOTAL /0/
      CALL INIT
      OPEN (15, STATUS = 'SCRATCH')
      WRITE (15, '(A)') 'the quick brown fox jumps over the lazy dog,',
     &  'the dog sleeps and the fox runs.', ' ',
     &  'over and over the fox jumps'
      REWIND 15
10    READ (15, '(A)', END = 30) LINE
      POS = 1
20    CALL GETWRD(LINE, POS, NEXT, MORE)
      IF (.NOT. MORE) GO TO 10
      TOTAL = TOTAL + 1
      CALL INSERT(NEXT)
      GO TO 20
30    CLOSE (15)
      CALL WALK
      PRINT *, 'WORDS', TOTAL, ' DIFFERENT', FREE - 1
      END
C     all nodes are free, each one is linked to the next
      SUBROUTINE INIT
      INTEGER POOL, I
      PARAMETER (POOL = 40)
      INTEGER LEFT(POOL), RIGHT(POOL), COUNT(POOL), FREE, ROOT
      COMMON /TREE/ LEFT, RIGHT, COUNT, FREE, ROOT
      DO 10 I = 1, POOL
10      RIGHT(I) = I + 1
      RIGHT(POOL) = 0
      FREE = 1
      ROOT = 0
      END
C     the next word of LINE from POS on, MORE is false without one
      SUBROUTINE GETWRD(LINE, POS, NEXT, MORE)
      CHARACTER*(*) LINE, NEXT
      INTEGER POS, FIRST
      LOGICAL MORE, LETTER
      CHARACTER C
      LETTER(C) = LGE(C, 'a') .AND. LLE(C, 'z')
      MORE = .FALSE.
      NEXT = ' '
      DO 10 FIRST = POS, LEN(LINE)
10      IF (LETTER(LINE(FIRST:FIRST))) GO TO 20
      RETURN
20    MORE = .TRUE.
      DO 30 POS = FIRST, LEN(LINE)
30      IF (.NOT. LETTER(LINE(POS:POS))) GO TO 40
40    NEXT = LINE(FIRST:POS - 1)
      END
      SUBROUTINE INSERT(NEXT)
      CHARACTER*(*) NEXT
      INTEGER POOL, NODE, PARENT
      PARAMETER (POOL = 40)
      CHARACTER*10 WORD(POOL)
      INTEGER LEFT(POOL), RIGHT(POOL), COUNT(POOL), FREE, ROOT
      COMMON /TREE/ LEFT, RIGHT, COUNT, FREE, ROOT
      COMMON /TEXTS/ WORD
      PARENT = 0
      NODE = ROOT
10    IF (NODE .NE. 0) THEN
        IF (WORD(NODE) .EQ. NEXT) THEN
          COUNT(NODE) = COUNT(NODE) + 1
          RETURN
        END IF
        PARENT = NODE
        IF (LLT(NEXT, WORD(NODE))) THEN
          NODE = LEFT(NODE)
        ELSE
          NODE = RIGHT(NODE)
        END IF
        GO TO 10
      END IF
      IF (FREE .EQ. 0) STOP 'NO FREE NODES'
      NODE = FREE
      FREE = RIGHT(NODE)
      WORD(NODE) = NEXT
      COUNT(NODE) = 1
      LEFT(NODE) = 0
      RIGHT(NODE) = 0
      IF (PARENT .EQ. 0) THEN
        ROOT = NODE
      ELSE IF (LLT(NEXT, WORD(PARENT))) THEN
        LEFT(PARENT) = NODE
      ELSE
        RIGHT(PARENT) = NODE
      END IF
      END
C     prints the words in order with a bar for their number
      SUBROUTINE WALK
      INTEGER POOL, NODE, TOP, I
      PARAMETER (POOL = 40)
      CHARACTER*10 WORD(POOL)
      INTEGER LEFT(POOL), RIGHT(POOL), COUNT(POOL), FREE, ROOT
      COMMON /TREE/ LEFT, RIGHT, COUNT, FREE, ROOT
      COMMON /TEXTS/ WORD
      INTEGER STACK(POOL)
      TOP = 0
      NODE = ROOT
10    IF (NODE .NE. 0) THEN
        TOP = TOP + 1
        STACK(TOP) = NODE
        NODE = LEFT(NODE)
        GO TO 10
      END IF
      IF (TOP .EQ. 0) RETURN
      NODE = STACK(TOP)
      TOP = TOP - 1
      PRINT 20, WORD(NODE), COUNT(NODE), ('#', I = 1, COUNT(NODE))
20    FORMAT (1X, A10, I3, 1X, 20A1)
      NODE = RIGHT(NODE)
      GO TO 10
      END
