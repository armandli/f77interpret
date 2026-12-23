      INTEGER*1 FUNCTION GET_RCODE()
      GET_RCODE=10
      RETURN
      END
      SUBROUTINE SUBN()
      WRITE (8,20000,err=500)GET_RCODE(), PNUM, TRADER
      FORMAT(3(i2.2,':')'emsg:function: ','return from foo rcode ',i5,
     +      ' pnum/trader/cusip ',i5.5,1x,i5.5,a12,' pidx=',i5.5)
      RETURN
      END
